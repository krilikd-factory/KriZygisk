//! Host tests for the config watcher, the transactional exclusion store and the cache
//! ordering (KriZygisk B11). Real Linux inotify on temporary directories; the only synthetic
//! input is the `IN_Q_OVERFLOW` record, fed through the same parser as kernel events.

use crate::cache_guard;
use crate::config_watch::{self, Hooks, ListWatch, Mode, Trigger, WatchState, WatchStatus};
use crate::exclude::{self, LoadError, Reconcile, Store};
use std::collections::HashMap;
use std::fs;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, AtomicU64, AtomicUsize, Ordering};
use std::sync::{Arc, Barrier, Mutex};
use std::thread;
use std::time::{Duration, Instant};

static SEQ: AtomicUsize = AtomicUsize::new(0);

struct TempDir(PathBuf);
impl TempDir {
    fn new(tag: &str) -> TempDir {
        let p = std::env::temp_dir().join(format!(
            "kz-{}-{}-{}",
            tag,
            std::process::id(),
            SEQ.fetch_add(1, Ordering::SeqCst)
        ));
        let _ = fs::remove_dir_all(&p);
        fs::create_dir_all(&p).unwrap();
        TempDir(p)
    }
}
impl Drop for TempDir {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

const LIST: &str = "com.example.alpha 10001 0 /data/user/0/a default 3003\n\
com.example.beta 10002 0 /data/user/0/b default 3003\n\
com.shared.one 10050 0 /data/user/0/s1 default 3003\n\
com.shared.two 10050 0 /data/user/0/s2 default 3003\n\
android 1000 0 /data/system platform 3003\n";

struct Env {
    _t: TempDir,
    dir: PathBuf,
    cfg: PathBuf,
    list: PathBuf,
}

fn env(tag: &str) -> Env {
    let t = TempDir::new(tag);
    let dir = t.0.join("work");
    fs::create_dir_all(&dir).unwrap();
    let list = t.0.join("packages.list");
    fs::write(&list, LIST).unwrap();
    Env {
        cfg: dir.join("config.prop"),
        dir,
        list,
        _t: t,
    }
}

/// What the WebUI does: write config.prop.tmp, then rename it over config.prop.
fn save_atomic(cfg: &Path, text: &str) {
    let tmp = cfg.with_file_name("config.prop.tmp");
    fs::write(&tmp, text).unwrap();
    fs::rename(&tmp, cfg).unwrap();
}

struct Running {
    store: Arc<Store>,
    status: Arc<WatchStatus>,
    results: Arc<Mutex<Vec<(Trigger, Reconcile)>>>,
    failed: Arc<AtomicBool>,
    watcher: Option<config_watch::Watcher>,
}

impl Running {
    fn batches(&self) -> usize {
        self.results.lock().unwrap().len()
    }
    fn last(&self) -> Option<(Trigger, Reconcile)> {
        self.results.lock().unwrap().last().copied()
    }
    fn wait_batches(&self, n: usize, ms: u64) -> bool {
        wait(ms, || self.batches() >= n)
    }
    fn stop(mut self) -> bool {
        self.watcher
            .take()
            .map(|w| w.stop_and_join(Duration::from_secs(2)))
            .unwrap_or(true)
    }
}

fn wait(ms: u64, mut f: impl FnMut() -> bool) -> bool {
    let end = Instant::now() + Duration::from_millis(ms);
    while Instant::now() < end {
        if f() {
            return true;
        }
        thread::sleep(Duration::from_millis(10));
    }
    f()
}

fn start(e: &Env) -> Running {
    start_with(e, config_watch::inotify_init, None)
}

type InitHook = Box<dyn Fn(&Store, &Path) + Send>;

fn start_with(
    e: &Env,
    init: fn() -> std::io::Result<std::os::fd::OwnedFd>,
    on_initial: Option<InitHook>,
) -> Running {
    let store = Arc::new(Store::new(e.cfg.clone(), e.list.clone()));
    let status = Arc::new(WatchStatus::default());
    let results = Arc::new(Mutex::new(Vec::new()));
    let failed = Arc::new(AtomicBool::new(false));
    let (s1, r1, cfg) = (Arc::clone(&store), Arc::clone(&results), e.cfg.clone());
    let (s2, f2) = (Arc::clone(&store), Arc::clone(&failed));
    let hooks = Hooks {
        on_batch: Box::new(move |t| {
            let r = s1.reconcile();
            if t == Trigger::Initial {
                if let Some(h) = &on_initial {
                    h(&s1, &cfg);
                }
            }
            r1.lock().unwrap().push((t, r));
        }),
        on_failure: Box::new(move || {
            s2.set_degraded(true);
            f2.store(true, Ordering::SeqCst);
        }),
    };
    let watcher = config_watch::spawn_with(
        e.cfg.clone(),
        Some(e.list.clone()),
        hooks,
        Arc::clone(&status),
        init,
    );
    Running {
        store,
        status,
        results,
        failed,
        watcher,
    }
}

// ---------------------------------------------------------------- parse contract

#[test]
fn parse_contract() {
    let c = exclude::parse_config(
        b"# comment\r\nexclude_apps=com.a, com.b ,,\r\nexclude_unmount=0\r\ncustom_linker=1\n",
    )
    .unwrap();
    assert_eq!(c.packages.len(), 2);
    assert!(!c.unmount);
    assert!(
        exclude::parse_config(b"").unwrap().unmount,
        "absent key keeps exclude_unmount=1"
    );
    assert!(
        exclude::parse_config(b"exclude_apps=\n")
            .unwrap()
            .packages
            .is_empty()
    );
    // duplicates: the last line wins (as before)
    assert_eq!(
        exclude::parse_config(b"exclude_apps=com.a\nexclude_apps=com.b\n")
            .unwrap()
            .packages
            .len(),
        1
    );
    assert_eq!(
        exclude::parse_config(b"exclude_apps=com.a\nexclude_ap"),
        Err(LoadError::Malformed),
        "a cut-off line"
    );
    assert_eq!(exclude::parse_config(b"=x\n"), Err(LoadError::Malformed));
    assert_eq!(
        exclude::parse_config(b"exclude_unmount=yes\n"),
        Err(LoadError::BadValue)
    );
    assert_eq!(
        exclude::parse_config(b"exclude_apps=com.a;rm -rf /\n"),
        Err(LoadError::BadPackage)
    );
    assert_eq!(
        exclude::parse_config(b"exclude_apps=$(id)\n"),
        Err(LoadError::BadPackage)
    );
    assert_eq!(
        exclude::parse_config(b"exclude_apps=com.a\0\n"),
        Err(LoadError::Nul)
    );
    assert_eq!(
        exclude::parse_config(&[b'a', b'=', 0xff, 0xfe]),
        Err(LoadError::NotUtf8)
    );
    let big = vec![b'#'; exclude::MAX_CONFIG_BYTES as usize + 1];
    assert_eq!(exclude::parse_config(&big), Err(LoadError::TooLarge));
}

// ---------------------------------------------------------------- B11 matrix

/// B11-1: An existing config is loaded once, correctly.
#[test]
fn b11_01_initial_load_once() {
    let e = env("b1");
    fs::write(&e.cfg, "exclude_apps=com.example.alpha\n").unwrap();
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    thread::sleep(Duration::from_millis(400));
    assert_eq!(
        *r.results.lock().unwrap(),
        vec![(Trigger::Initial, Reconcile::Initial)]
    );
    assert_eq!(r.store.lookup(10001).unmount, Some(true));
    assert_eq!(r.store.stats().reload_total, 1);
    assert_eq!(r.status.mode(), Mode::Inotify);
    assert_eq!(r.status.watch_state(), WatchState::Active);
    assert!(r.stop());
}

/// B11-2: A direct write ends with IN_CLOSE_WRITE and is applied.
#[test]
fn b11_02_direct_write() {
    let e = env("b2");
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    fs::write(&e.cfg, "exclude_apps=com.example.beta\n").unwrap();
    assert!(r.wait_batches(2, 2000));
    assert_eq!(r.last().unwrap().1, Reconcile::Applied);
    assert_eq!(r.store.lookup(10002).unmount, Some(true));
    assert!(r.stop());
}

/// B11-3: The WebUI's .tmp + rename is applied, and the watch survives repeated saves.
#[test]
fn b11_03_atomic_rename_keeps_watch() {
    let e = env("b3");
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    for (i, pkg) in ["com.example.alpha", "com.example.beta", "com.example.alpha"]
        .iter()
        .enumerate()
    {
        save_atomic(&e.cfg, &format!("exclude_apps={}\n", pkg));
        assert!(r.wait_batches(2 + i, 2000), "save {} not seen", i);
        assert_eq!(r.last().unwrap().1, Reconcile::Applied);
    }
    assert_eq!(r.store.lookup(10001).unmount, Some(true));
    assert_eq!(r.store.lookup(10002).unmount, None);
    assert!(r.stop());
}

/// B11-4: A burst of saves is coalesced into a bounded number of reconciles; the last wins.
#[test]
fn b11_04_burst_coalesced() {
    let e = env("b4");
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    for i in 0..60 {
        let pkg = if i % 2 == 0 {
            "com.example.alpha"
        } else {
            "com.example.beta"
        };
        save_atomic(
            &e.cfg,
            &format!("exclude_apps={}\nexclude_unmount={}\n", pkg, i % 2),
        );
    }
    save_atomic(&e.cfg, "exclude_apps=com.example.beta\nexclude_unmount=0\n");
    thread::sleep(config_watch::MAX_DELAY + Duration::from_millis(600));
    let n = r.batches() - 1;
    assert!((1..=3).contains(&n), "61 saves -> {} reconciles", n);
    assert_eq!(
        r.store.lookup(10002).unmount,
        Some(false),
        "the final state did not win"
    );
    assert_eq!(r.store.lookup(10001).unmount, None);
    assert!(r.status.coalesced_events_total.load(Ordering::SeqCst) >= 61);
    assert!(r.stop());
}

/// B11-5: The same content written again changes neither the generation nor the cache.
#[test]
fn b11_05_same_content_unchanged() {
    let e = env("b5");
    fs::write(&e.cfg, "exclude_apps=com.example.alpha\n").unwrap();
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    let g = r.store.generation();
    save_atomic(
        &e.cfg,
        "# reordered, same meaning\nexclude_apps= com.example.alpha \n",
    );
    assert!(r.wait_batches(2, 2000));
    assert_eq!(r.last().unwrap().1, Reconcile::Unchanged);
    assert_eq!(r.store.generation(), g);
    assert!(r.stop());
}

/// B11-6: Delete -> recreate of the file, and of the watched directory, without polling.
#[test]
fn b11_06_delete_recreate_file_and_dir() {
    let e = env("b6");
    fs::write(&e.cfg, "exclude_apps=com.example.alpha\n").unwrap();
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    fs::remove_file(&e.cfg).unwrap();
    assert!(r.wait_batches(2, 2000));
    assert_eq!(
        r.last().unwrap().1,
        Reconcile::Applied,
        "intentional delete = defaults"
    );
    assert_eq!(r.store.lookup(10001).unmount, None);
    save_atomic(&e.cfg, "exclude_apps=com.example.alpha\n");
    assert!(r.wait_batches(3, 2000));
    assert_eq!(r.store.lookup(10001).unmount, Some(true));

    // The whole directory goes away: the nearest ancestor is watched for it.
    fs::remove_dir_all(&e.dir).unwrap();
    assert!(wait(2000, || r.status.watch_state() == WatchState::Ancestor));
    assert!(wait(2000, || r.store.lookup(10001).unmount.is_none()));
    // Let the batch for the delete finish (its quiet period is a bounded, event-started wait).
    thread::sleep(config_watch::MAX_DELAY + Duration::from_millis(200));
    let wake = r.status.wakeups_total.load(Ordering::SeqCst);
    thread::sleep(Duration::from_millis(1500));
    assert_eq!(
        r.status.wakeups_total.load(Ordering::SeqCst),
        wake,
        "woke up while the directory is gone (polling)"
    );
    fs::create_dir_all(&e.dir).unwrap();
    assert!(
        wait(2000, || r.status.watch_state() == WatchState::Active),
        "directory came back, watch not re-established"
    );
    save_atomic(&e.cfg, "exclude_apps=com.example.beta\n");
    assert!(wait(2000, || r.store.lookup(10002).unmount == Some(true)));
    assert!(r.status.rewatch_total.load(Ordering::SeqCst) >= 2);
    assert!(r.stop());
}

/// B11-7 + 8: Malformed, partial, invalid UTF-8 and oversized files keep the last good list
/// (no generation change), and a later valid file is applied.
#[test]
fn b11_07_08_errors_keep_lkg_then_recover() {
    let e = env("b7");
    fs::write(&e.cfg, "exclude_apps=com.example.alpha\n").unwrap();
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    let g = r.store.generation();
    let mut n = 1;
    let bad: Vec<(Vec<u8>, LoadError)> = vec![
        (
            b"exclude_apps=com.example.beta\nexclude_unm".to_vec(),
            LoadError::Malformed,
        ),
        (vec![b'a', b'=', 0xc3, 0x28], LoadError::NotUtf8),
        (b"exclude_unmount=2\n".to_vec(), LoadError::BadValue),
        (b"exclude_apps=com.x\0\n".to_vec(), LoadError::Nul),
        (
            vec![b'#'; exclude::MAX_CONFIG_BYTES as usize + 10],
            LoadError::TooLarge,
        ),
    ];
    for (bytes, code) in bad {
        let tmp = e.cfg.with_file_name("config.prop.tmp");
        fs::write(&tmp, &bytes).unwrap();
        fs::rename(&tmp, &e.cfg).unwrap();
        n += 1;
        assert!(r.wait_batches(n, 2000));
        assert_eq!(r.last().unwrap().1, Reconcile::Error(code));
        assert_eq!(r.store.generation(), g, "an error moved the generation");
        assert_eq!(
            r.store.lookup(10001).unmount,
            Some(true),
            "last-known-good lost on {:?}",
            code
        );
        assert_eq!(r.store.stats().last_error, Some(code));
    }
    save_atomic(&e.cfg, "exclude_apps=com.example.beta\n");
    n += 1;
    assert!(r.wait_batches(n, 2000));
    assert_eq!(r.last().unwrap().1, Reconcile::Applied);
    assert_eq!(r.store.lookup(10002).unmount, Some(true));
    assert_eq!(r.store.lookup(10001).unmount, None);
    assert!(r.stop());
}

/// B11-9: A valid empty list is a deliberate clear: applied, generation up.
#[test]
fn b11_09_valid_empty_list_applies() {
    let e = env("b9");
    fs::write(&e.cfg, "exclude_apps=com.example.alpha\n").unwrap();
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    let g = r.store.generation();
    save_atomic(&e.cfg, "exclude_apps=\n");
    assert!(r.wait_batches(2, 2000));
    assert_eq!(r.last().unwrap().1, Reconcile::Applied);
    assert!(r.store.generation() > g);
    assert_eq!(r.store.lookup(10001).unmount, None);
    assert!(r.stop());
}

fn overflow_record() -> Vec<u8> {
    let ev = libc::inotify_event {
        wd: -1,
        mask: libc::IN_Q_OVERFLOW,
        cookie: 0,
        len: 0,
    };
    let p = &ev as *const libc::inotify_event as *const u8;
    unsafe { std::slice::from_raw_parts(p, std::mem::size_of::<libc::inotify_event>()) }.to_vec()
}

/// B11-10: IN_Q_OVERFLOW: counted, watches rebuilt, full reconcile, then idle again.
#[test]
fn b11_10_overflow_full_reconcile_no_busy_loop() {
    let e = env("b10");
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    r.watcher.as_ref().unwrap().inject(&overflow_record());
    assert!(r.wait_batches(2, 2000));
    assert_eq!(r.last().unwrap().0, Trigger::Full);
    assert_eq!(r.status.overflow_total.load(Ordering::SeqCst), 1);
    assert_eq!(r.status.watch_state(), WatchState::Active);
    let w = r.status.wakeups_total.load(Ordering::SeqCst);
    thread::sleep(Duration::from_millis(1000));
    assert_eq!(
        r.status.wakeups_total.load(Ordering::SeqCst),
        w,
        "woke up after the overflow was handled"
    );
    save_atomic(&e.cfg, "exclude_apps=com.example.alpha\n");
    assert!(r.wait_batches(3, 2000), "events lost after the rebuild");
    assert!(r.stop());
}

/// B11-11: Other files in the directory never trigger a reload.
#[test]
fn b11_11_unrelated_files_ignored() {
    let e = env("b11");
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    fs::write(e.dir.join("watcher.status"), "x=1\n").unwrap();
    fs::rename(
        e.dir.join("watcher.status"),
        e.dir.join("watcher.status.old"),
    )
    .unwrap();
    fs::write(
        e.dir.join("config.prop.tmp"),
        "exclude_apps=com.example.alpha\n",
    )
    .unwrap();
    fs::write(e.dir.join("module.prop"), "id=zygisksu\n").unwrap();
    fs::write(e.dir.join("spoof.prop"), "ro.debuggable=0\n").unwrap();
    fs::remove_file(e.dir.join("module.prop")).unwrap();
    thread::sleep(Duration::from_millis(600));
    assert_eq!(r.batches(), 1, "an unrelated file triggered a reload");
    assert!(r.status.ignored_events_total.load(Ordering::SeqCst) >= 5);
    assert_eq!(r.store.stats().reload_total, 1);
    assert!(r.stop());
}

extern "C" fn noop_handler(_: libc::c_int) {}

/// B11-12: EINTR in poll and a transient read error do not end the thread or spin.
#[test]
fn b11_12_eintr_and_transient_read_error() {
    unsafe {
        let mut sa: libc::sigaction = std::mem::zeroed();
        sa.sa_sigaction = noop_handler as *const () as usize;
        sa.sa_flags = 0; // no SA_RESTART: poll() returns EINTR
        libc::sigaction(libc::SIGUSR2, &sa, std::ptr::null_mut());
    }
    let e = env("b12");
    fs::write(&e.cfg, "exclude_apps=com.example.alpha\n").unwrap();
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    let tid = r.watcher.as_ref().unwrap().pthread();
    for _ in 0..5 {
        unsafe { libc::pthread_kill(tid, libc::SIGUSR2) };
        thread::sleep(Duration::from_millis(30));
    }
    assert!(wait(1000, || r
        .status
        .interrupted_total
        .load(Ordering::SeqCst)
        >= 1));
    // A transient read error: config.prop is (briefly) a directory.
    fs::remove_file(&e.cfg).unwrap();
    assert!(r.wait_batches(2, 2000));
    let tmp = e.dir.join("x");
    fs::create_dir(&tmp).unwrap();
    fs::rename(&tmp, &e.cfg).unwrap();
    assert!(r.wait_batches(3, 2000));
    assert_eq!(r.last().unwrap().1, Reconcile::Error(LoadError::Io));
    fs::remove_dir(&e.cfg).unwrap();
    assert!(r.wait_batches(4, 2000));
    save_atomic(&e.cfg, "exclude_apps=com.example.beta\n");
    assert!(r.wait_batches(5, 2000));
    assert_eq!(r.store.lookup(10002).unmount, Some(true));
    assert_eq!(r.status.mode(), Mode::Inotify, "thread ended");
    assert!(!r.failed.load(Ordering::SeqCst));
    assert!(r.stop());
}

fn failing_init() -> std::io::Result<std::os::fd::OwnedFd> {
    Err(std::io::Error::from_raw_os_error(libc::EMFILE))
}

/// B11-13: inotify unavailable: documented degraded mode - no thread, per-request reads, no cache.
#[test]
fn b11_13_init_failure_degraded() {
    let e = env("b13");
    fs::write(&e.cfg, "exclude_apps=com.example.alpha\n").unwrap();
    let r = start_with(&e, failing_init, None);
    assert!(r.watcher.is_none(), "a thread started without inotify");
    assert!(r.failed.load(Ordering::SeqCst));
    assert!(r.store.degraded());
    assert_eq!(r.status.mode(), Mode::Degraded);
    assert_eq!(r.status.last_error(), Some("inotify_init"));
    assert_eq!(r.store.lookup(10001).unmount, Some(true));
    // A change is seen by the very next lookup, with no watcher at all.
    save_atomic(&e.cfg, "exclude_apps=com.example.beta\n");
    let lk = r.store.lookup(10002);
    assert_eq!(lk.unmount, Some(true));
    assert!(lk.result.changed());
    // The cache refuses entries while the watcher is not running.
    let cache = Mutex::new(HashMap::new());
    let allowed = AtomicBool::new(false);
    assert!(!cache_guard::insert_if_current(
        &cache,
        lk.generation,
        || r.store.generation(),
        || allowed.load(Ordering::SeqCst),
        |c| {
            c.insert(10002u32, 1u32);
        }
    ));
    assert!(cache.lock().unwrap().is_empty());
}

/// B11-14: stop() wakes the blocked poll and the thread joins within the bound.
#[test]
fn b11_14_stop_wakes_and_joins() {
    let e = env("b14");
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    thread::sleep(Duration::from_millis(200)); // blocked in poll(-1) now
    let status = Arc::clone(&r.status);
    let t = Instant::now();
    assert!(r.stop(), "did not join");
    assert!(
        t.elapsed() < Duration::from_millis(500),
        "join took {:?}",
        t.elapsed()
    );
    assert_eq!(status.mode(), Mode::Stopped);
}

/// B11-15: The cache race, step by step: an answer computed from the old list must not land
/// in the cache after the new list was published and the cache cleared.
#[test]
fn b11_15_cache_race_deterministic() {
    let e = env("b15");
    fs::write(&e.cfg, "exclude_apps=com.example.alpha\n").unwrap();
    let store = Arc::new(Store::new(e.cfg.clone(), e.list.clone()));
    assert_eq!(store.reconcile(), Reconcile::Initial);
    let cache: Arc<Mutex<HashMap<u32, Option<bool>>>> = Arc::new(Mutex::new(HashMap::new()));
    for guarded in [true, false] {
        cache.lock().unwrap().clear();
        save_atomic(&e.cfg, "exclude_apps=com.example.alpha\n");
        store.reconcile();
        let computed = Arc::new(Barrier::new(2));
        let published = Arc::new(Barrier::new(2));
        let (s, c, b1, b2) = (
            Arc::clone(&store),
            Arc::clone(&cache),
            Arc::clone(&computed),
            Arc::clone(&published),
        );
        let worker = thread::spawn(move || {
            let lk = s.lookup(10001); // computed from the list that excludes alpha
            b1.wait();
            b2.wait(); // the reload happens here
            if guarded {
                cache_guard::insert_if_current(
                    &c,
                    lk.generation,
                    || s.generation(),
                    || true,
                    |m| {
                        m.insert(10001, lk.unmount);
                    },
                )
            } else {
                c.lock().unwrap().insert(10001, lk.unmount);
                true
            }
        });
        computed.wait();
        save_atomic(&e.cfg, "exclude_apps=\n");
        assert_eq!(store.reconcile(), Reconcile::Applied);
        cache_guard::invalidate(&cache, |m| m.clear());
        published.wait();
        let inserted = worker.join().unwrap();
        let stale = cache.lock().unwrap().get(&10001).copied() == Some(Some(true));
        if guarded {
            assert!(!inserted && !stale, "guarded store left a stale answer");
        } else {
            assert!(
                stale,
                "the unguarded protocol should show the stale answer (the bug this guards)"
            );
        }
    }
}

/// 15b. Stress: lookups and reloads in parallel; after the last reload no cached answer may
/// disagree with the published list.
#[test]
fn b11_15b_cache_race_stress() {
    let e = env("b15b");
    fs::write(&e.cfg, "exclude_apps=com.example.alpha\n").unwrap();
    let store = Arc::new(Store::new(e.cfg.clone(), e.list.clone()));
    store.reconcile();
    let cache: Arc<Mutex<HashMap<u32, Option<bool>>>> = Arc::new(Mutex::new(HashMap::new()));
    let stop = Arc::new(AtomicBool::new(false));
    let inserts = Arc::new(AtomicU64::new(0));
    let mut workers = Vec::new();
    for _ in 0..4 {
        let (s, c, st, ins) = (
            Arc::clone(&store),
            Arc::clone(&cache),
            Arc::clone(&stop),
            Arc::clone(&inserts),
        );
        workers.push(thread::spawn(move || {
            while !st.load(Ordering::SeqCst) {
                for uid in [10001u32, 10002] {
                    let lk = s.lookup(uid);
                    if cache_guard::insert_if_current(
                        &c,
                        lk.generation,
                        || s.generation(),
                        || true,
                        |m| {
                            m.insert(uid, lk.unmount);
                        },
                    ) {
                        ins.fetch_add(1, Ordering::Relaxed);
                    }
                }
            }
        }));
    }
    let rounds = 400;
    for i in 0..rounds {
        let pkg = if i % 2 == 0 {
            "com.example.beta"
        } else {
            "com.example.alpha"
        };
        save_atomic(&e.cfg, &format!("exclude_apps={}\n", pkg));
        if store.reconcile().changed() {
            cache_guard::invalidate(&cache, |m| m.clear());
        }
    }
    stop.store(true, Ordering::SeqCst);
    for w in workers {
        w.join().unwrap();
    }
    for (uid, cached) in cache.lock().unwrap().iter() {
        assert_eq!(
            *cached,
            store.lookup(*uid).unmount,
            "stale cached answer for {} after {} reloads",
            uid,
            rounds
        );
    }
    assert!(inserts.load(Ordering::SeqCst) > 0);
    eprintln!(
        "cache stress: {} reloads, {} guarded inserts",
        rounds,
        inserts.load(Ordering::SeqCst)
    );
}

/// B11-16: packages.list: lazy reload on change, the shared-uid all-or-none rule, system uids.
#[test]
fn b11_16_packages_list_and_shared_uid() {
    let e = env("b16");
    fs::write(&e.cfg, "exclude_apps=com.shared.one,android\n").unwrap();
    let store = Store::new(e.cfg.clone(), e.list.clone());
    assert_eq!(
        store.lookup(10050).unmount,
        None,
        "one of two shared-uid packages excluded the uid"
    );
    assert_eq!(store.lookup(1000).unmount, None, "a system uid matched");
    fs::write(&e.cfg, "exclude_apps=com.shared.one,com.shared.two\n").unwrap();
    assert_eq!(
        store.lookup(10050).unmount,
        Some(true),
        "lazy config reload"
    );
    // A new package joins the shared uid (packages.list is not watched): the lazy check sees it.
    let mut l = LIST.to_string();
    l.push_str("com.shared.three 10050 0 /data/user/0/s3 default 3003\n");
    fs::write(&e.list, l).unwrap();
    let lk = store.lookup(10050);
    assert_eq!(lk.unmount, None, "packages.list change not picked up");
    assert!(lk.result.changed());
    // packages.list unreadable while a list is configured: keep the last good answer.
    fs::remove_file(&e.list).unwrap();
    fs::write(&e.cfg, "exclude_apps=com.example.alpha\n").unwrap();
    assert_eq!(store.reconcile(), Reconcile::Error(LoadError::PackagesList));
    assert_eq!(store.lookup(10050).unmount, None);
}

/// B11-17: The status snapshot has counts and codes only - no package name, value or path.
#[test]
fn b11_17_status_sanitized() {
    let e = env("b17");
    fs::write(
        &e.cfg,
        "exclude_apps=com.example.alpha\nexclude_unmount=0\n",
    )
    .unwrap();
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    save_atomic(&e.cfg, "exclude_apps=com.secret.bank\nexclude_unmount=2\n");
    assert!(r.wait_batches(2, 2000));
    let text = config_watch::render_status(&r.status, &r.store.stats(), r.store.generation());
    for key in [
        "watcher_mode=inotify",
        "watcher_watch_state=active",
        "reload_total=2",
        "reload_success=1",
        "reload_error=1",
        "reload_unchanged=0",
        "coalesced_events_total=",
        "overflow_total=0",
        "rewatch_total=0",
        "last_result=error",
        "last_error=bad_value",
        "last_reload_monotonic_ms=",
        "generation=1",
    ] {
        assert!(text.contains(key), "missing {} in\n{}", key, text);
    }
    for leak in ["com.", "secret", "alpha", "exclude_", "/", "packages"] {
        assert!(!text.contains(leak), "status leaks {:?}:\n{}", leak, text);
    }
    assert!(r.stop());
}

/// B11-18: Healthy idle: 65 s with no reload, no status tick and no timed wakeup at all.
/// (The 1 Hz loop it replaces would have run about 65 checks in the same time.)
#[test]
fn b11_18_idle_65s_no_wakeups() {
    let e = env("b18");
    fs::write(&e.cfg, "exclude_apps=com.example.alpha\n").unwrap();
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    thread::sleep(Duration::from_millis(300));
    let (w0, b0, t0) = (
        r.status.wakeups_total.load(Ordering::SeqCst),
        r.batches(),
        r.store.stats().reload_total,
    );
    thread::sleep(Duration::from_secs(65));
    let (w1, b1, t1) = (
        r.status.wakeups_total.load(Ordering::SeqCst),
        r.batches(),
        r.store.stats().reload_total,
    );
    eprintln!(
        "idle 65 s: wakeups {} -> {}, batches {} -> {}, reloads {} -> {}",
        w0, w1, b0, b1, t0, t1
    );
    assert_eq!((w1, b1, t1), (w0, b0, t0));
    assert!(r.stop());
}

/// B11-19: A change right after the watch was registered and the first read was taken is not
/// lost: it is queued, and a second reconcile publishes it.
#[test]
fn b11_19_change_after_registration_not_lost() {
    let e = env("b19");
    fs::write(&e.cfg, "exclude_apps=com.example.alpha\n").unwrap();
    let hook: InitHook = Box::new(|_s, cfg| save_atomic(cfg, "exclude_apps=com.example.beta\n"));
    let r = start_with(&e, config_watch::inotify_init, Some(hook));
    assert!(
        r.wait_batches(2, 2000),
        "the change between the first read and the loop was lost"
    );
    assert_eq!(
        r.results.lock().unwrap()[0],
        (Trigger::Initial, Reconcile::Initial)
    );
    assert_eq!(r.last().unwrap().1, Reconcile::Applied);
    assert_eq!(r.store.lookup(10002).unmount, Some(true));
    assert_eq!(r.store.lookup(10001).unmount, None);
    assert!(r.stop());
}

/// The parent directory missing at start: the ancestor is watched, then the directory and
/// the file appear and are picked up without a timer.
#[test]
fn b11_06b_dir_missing_at_start() {
    let e = env("b6b");
    fs::remove_dir_all(&e.dir).unwrap();
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    assert_eq!(r.status.watch_state(), WatchState::Ancestor);
    fs::create_dir_all(&e.dir).unwrap();
    assert!(wait(2000, || r.status.watch_state() == WatchState::Active));
    save_atomic(&e.cfg, "exclude_apps=com.example.alpha\n");
    assert!(wait(2000, || r.store.lookup(10001).unmount == Some(true)));
    assert!(r.stop());
}

/// The parser on hostile buffers: truncated records and odd names never panic.
#[test]
fn classify_truncated_and_names() {
    let mut buf = overflow_record();
    buf.extend_from_slice(&[1, 2, 3]); // a partial trailing record
    let a = config_watch::classify(&buf, 1, -1, b"config.prop", b"");
    assert!(a.overflow && a.rewatch);
    let name = b"config.prop\0\0\0\0\0";
    let ev = libc::inotify_event {
        wd: 1,
        mask: libc::IN_CLOSE_WRITE,
        cookie: 0,
        len: name.len() as u32,
    };
    let mut b = unsafe {
        std::slice::from_raw_parts(
            &ev as *const _ as *const u8,
            std::mem::size_of::<libc::inotify_event>(),
        )
    }
    .to_vec();
    b.extend_from_slice(name);
    assert_eq!(
        config_watch::classify(&b, 1, -1, b"config.prop", b"").relevant,
        1
    );
    assert_eq!(
        config_watch::classify(&b, 1, -1, b"config.pro", b"").relevant,
        0
    );
    assert_eq!(
        config_watch::classify(&b, 2, -1, b"config.prop", b"").relevant,
        0,
        "another descriptor"
    );
}

/// Debounce wait: the poll timeout to the batch deadline was truncated to whole milliseconds,
/// so the last sub-millisecond of every debounce became a 0 ms poll() that spun until the
/// deadline: about 2000 wakeups for ONE config save on the host. Rounded up, a save costs a
/// handful (the events and the deadline).
#[test]
fn debounce_wait_does_not_spin() {
    let e = env("spin");
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    let mut worst = 0;
    for i in 0..5u64 {
        thread::sleep(Duration::from_millis(300));
        let w0 = r.status.wakeups_total.load(Ordering::SeqCst);
        save_atomic(&e.cfg, &format!("exclude_apps=com.example.spin{i}\n"));
        assert!(r.wait_batches(2 + i as usize, 3000), "save {i} produced no batch");
        thread::sleep(Duration::from_millis(300));
        worst = worst.max(r.status.wakeups_total.load(Ordering::SeqCst) - w0);
    }
    eprintln!("debounce_wait_does_not_spin: worst {worst} wakeups for one save");
    assert!(worst <= 8, "debounce wait spun: {worst} wakeups for one save");
    assert!(r.stop());
}

// ---------------------------------------------------------------- packages.list watch

/// What PackageManagerService does: write packages.list.tmp, then rename it over the list.
fn save_list_atomic(list: &Path, text: &str) {
    let tmp = list.with_file_name("packages.list.tmp");
    fs::write(&tmp, text).unwrap();
    fs::rename(&tmp, list).unwrap();
}

/// From NyaZygisk 34d188f: a packages.list rewrite triggers a reconcile by itself, so an
/// excluded package's new uid (or a peer joining its shared uid) is published at once rather
/// than on the next lazy check; unrelated files in the same directory are ignored.
#[test]
fn packages_list_watch_reconciles_on_change() {
    let e = env("pl");
    fs::write(&e.cfg, "exclude_apps=com.example.beta\n").unwrap();
    let r = start(&e);
    assert!(r.wait_batches(1, 2000));
    assert_eq!(r.status.list_watch(), ListWatch::Active);
    let g0 = r.store.generation();

    // Same directory, other names: no batch.
    let dir = e.list.parent().unwrap();
    fs::write(dir.join("packages.xml"), "<packages/>").unwrap();
    fs::write(dir.join("packages.list.tmp"), "x").unwrap();
    fs::remove_file(dir.join("packages.list.tmp")).unwrap();
    thread::sleep(Duration::from_millis(600));
    assert_eq!(r.batches(), 1, "an unrelated file triggered a reload");

    // beta reinstalled under a new uid: the watcher publishes it with no lookup involved.
    save_list_atomic(&e.list, &LIST.replace("com.example.beta 10002", "com.example.beta 10007"));
    assert!(r.wait_batches(2, 2000), "packages.list change not seen by the watcher");
    assert_eq!(r.last().unwrap(), (Trigger::Events, Reconcile::Applied));
    assert!(r.store.generation() > g0);

    // An in-place write (close after write) counts too.
    fs::write(&e.list, LIST).unwrap();
    assert!(r.wait_batches(3, 2000));
    assert_eq!(r.store.lookup(10002).unmount, Some(true));
    assert_eq!(r.store.lookup(10007).unmount, None);

    let text = config_watch::render_status(&r.status, &r.store.stats(), r.store.generation());
    assert!(text.contains("app_list_watch=active\n"), "{}", text);
    assert!(r.stop());
}

/// The list watch is best effort: if it cannot be set up the config watch runs as before and
/// the status says so.
#[test]
fn packages_list_watch_unavailable_keeps_config_watch() {
    let e = env("plu");
    let store = Arc::new(Store::new(e.cfg.clone(), e.list.clone()));
    let status = Arc::new(WatchStatus::default());
    let n = Arc::new(AtomicUsize::new(0));
    let (s1, n1) = (Arc::clone(&store), Arc::clone(&n));
    let hooks = Hooks {
        on_batch: Box::new(move |_| {
            s1.reconcile();
            n1.fetch_add(1, Ordering::SeqCst);
        }),
        on_failure: Box::new(|| {}),
    };
    let missing = e.list.parent().unwrap().join("no-such-dir").join("packages.list");
    let w = config_watch::spawn_with(
        e.cfg.clone(),
        Some(missing),
        hooks,
        Arc::clone(&status),
        config_watch::inotify_init,
    )
    .unwrap();
    assert!(wait(2000, || n.load(Ordering::SeqCst) >= 1));
    assert_eq!(status.list_watch(), ListWatch::Unavailable);
    assert_eq!(status.mode(), Mode::Inotify);
    save_atomic(&e.cfg, "exclude_apps=com.example.alpha\n");
    assert!(wait(2000, || n.load(Ordering::SeqCst) >= 2));
    assert_eq!(store.lookup(10001).unmount, Some(true));
    assert!(w.stop_and_join(Duration::from_secs(2)));
}

/// The list parser: only exact `packages.list` names on the list descriptor count, and the
/// directory going away asks for a re-watch.
#[test]
fn classify_list_names_and_self_gone() {
    fn rec(wd: i32, mask: u32, name: &[u8]) -> Vec<u8> {
        let mut padded = name.to_vec();
        padded.resize((name.len() + 1).div_ceil(8) * 8, 0);
        let len = if name.is_empty() { 0 } else { padded.len() as u32 };
        let ev = libc::inotify_event {
            wd,
            mask,
            cookie: 0,
            len,
        };
        let mut b = unsafe {
            std::slice::from_raw_parts(
                &ev as *const _ as *const u8,
                std::mem::size_of::<libc::inotify_event>(),
            )
        }
        .to_vec();
        if !name.is_empty() {
            b.extend_from_slice(&padded);
        }
        b
    }
    let n = b"packages.list";
    assert_eq!(config_watch::classify_list(&rec(3, libc::IN_MOVED_TO, n), 3, n).relevant, 1);
    assert_eq!(config_watch::classify_list(&rec(3, libc::IN_CLOSE_WRITE, n), 3, n).relevant, 1);
    assert_eq!(config_watch::classify_list(&rec(4, libc::IN_MOVED_TO, n), 3, n).relevant, 0);
    let a = config_watch::classify_list(&rec(3, libc::IN_MOVED_TO, b"packages.list.tmp"), 3, n);
    assert_eq!((a.relevant, a.ignored), (0, 1));
    assert!(config_watch::classify_list(&rec(3, libc::IN_DELETE_SELF, b""), 3, n).rewatch);
    let mut buf = overflow_record();
    buf.extend_from_slice(&[9, 9]);
    let a = config_watch::classify_list(&buf, 3, n);
    assert!(a.overflow && !a.rewatch);
}
