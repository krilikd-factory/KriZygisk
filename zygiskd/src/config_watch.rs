// src/config_watch.rs

//! Event-driven watcher for `config.prop` (KriZygisk).
//!
//! Replaces the one-second `stat()` loop. The thread blocks in `poll()` with no timeout on
//! an inotify descriptor and a stop eventfd, so an idle daemon has no timed wakeup at all.
//!
//! - The watch is on the *directory* holding `config.prop`, not on the file: the WebUI saves
//!   with `config.prop.tmp` + `mv`, which replaces the inode, so a watch on the old inode
//!   would go silent after the first save.
//! - Only events naming exactly `config.prop` count (close-after-write, moved in, moved out,
//!   deleted); `config.prop.tmp`, `watcher.status`, `module.prop`, `spoof.prop` and anything
//!   else in the directory are read and dropped. A create without a close-after-write is not
//!   a finished write and is not acted on either.
//! - The watch is registered before the first read, so a change in between is queued and
//!   triggers a second reconcile instead of being lost.
//! - A burst of events is coalesced: after the first relevant event the thread waits for a
//!   short quiet period (bounded, so a writer that never stops cannot postpone a reload
//!   forever), then runs one reconcile, then blocks again with no timeout.
//! - If the directory is missing, the nearest existing ancestor is watched for the next path
//!   component to appear; the directory being deleted or moved re-establishes the watches
//!   from the event itself. No retry timer exists.
//! - `IN_Q_OVERFLOW` means events were lost: the watches are rebuilt and a full reconcile
//!   runs; it is counted.
//! - A failure of the watcher itself is reported to the caller, which then serves every
//!   lookup with a fresh read and stops using the shared cache (see `zygiskd.rs`). The old
//!   one-second loop is never brought back.
//! - `packages.list` (from NyaZygisk 34d188f, reworked): its directory is watched on a second
//!   inotify descriptor, so its watch descriptors can never collide with the config ones even
//!   when both paths share a directory. Events naming exactly `packages.list` join the same
//!   debounced batch, so an install, reinstall or uid change refreshes the resolved app ids and
//!   flushes cached answers at once instead of on the next cache miss. This watch is best
//!   effort: if it cannot be set up or is lost, it is dropped (`app_list_watch=unavailable`),
//!   the config watch carries on, and the lazy `packages.list` check in `Store::lookup` covers
//!   it as before. It is re-tried only when the config watches are rebuilt; no timer.

use std::ffi::{CString, OsStr};
use std::io;
use std::os::fd::{AsRawFd, FromRawFd, OwnedFd, RawFd};
use std::os::unix::ffi::OsStrExt;
use std::path::{Path, PathBuf};
use std::sync::Arc;
use std::sync::atomic::{AtomicU8, AtomicU64, Ordering};
use std::thread::{self, JoinHandle};
use std::time::{Duration, Instant};

/// Quiet period after the last relevant event before a reconcile.
pub const DEBOUNCE: Duration = Duration::from_millis(150);
/// Longest a burst may postpone a reconcile.
pub const MAX_DELAY: Duration = Duration::from_millis(1000);

const DIR_MASK: u32 = libc::IN_CLOSE_WRITE
    | libc::IN_MOVED_TO
    | libc::IN_CREATE
    | libc::IN_DELETE
    | libc::IN_MOVED_FROM
    | libc::IN_DELETE_SELF
    | libc::IN_MOVE_SELF
    | libc::IN_ONLYDIR;
const ANCESTOR_MASK: u32 = libc::IN_CREATE
    | libc::IN_MOVED_TO
    | libc::IN_DELETE_SELF
    | libc::IN_MOVE_SELF
    | libc::IN_ONLYDIR;
const LIST_DIR_MASK: u32 = libc::IN_CLOSE_WRITE
    | libc::IN_MOVED_TO
    | libc::IN_DELETE
    | libc::IN_MOVED_FROM
    | libc::IN_DELETE_SELF
    | libc::IN_MOVE_SELF
    | libc::IN_ONLYDIR;
/// Events on `config.prop` (or `packages.list`) that mean its content may differ now.
const FILE_EVENTS: u32 =
    libc::IN_CLOSE_WRITE | libc::IN_MOVED_TO | libc::IN_DELETE | libc::IN_MOVED_FROM;
const SELF_GONE: u32 = libc::IN_DELETE_SELF | libc::IN_MOVE_SELF | libc::IN_IGNORED;

/// What the watcher is doing, for the status snapshot.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Mode {
    /// Not started yet.
    Starting = 0,
    /// inotify is running.
    Inotify = 1,
    /// inotify could not be set up; lookups re-read per request.
    Degraded = 2,
    /// The thread stopped after an error; lookups re-read per request.
    Error = 3,
    /// Stopped on request.
    Stopped = 4,
}

impl Mode {
    pub fn code(self) -> &'static str {
        match self {
            Mode::Starting => "starting",
            Mode::Inotify => "inotify",
            Mode::Degraded => "degraded",
            Mode::Error => "error",
            Mode::Stopped => "stopped",
        }
    }
    fn from_u8(v: u8) -> Mode {
        match v {
            1 => Mode::Inotify,
            2 => Mode::Degraded,
            3 => Mode::Error,
            4 => Mode::Stopped,
            _ => Mode::Starting,
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum WatchState {
    /// The directory holding `config.prop` is watched.
    Active = 0,
    /// The directory is missing; an existing ancestor is watched for it to appear.
    Ancestor = 1,
    /// Nothing is watched.
    Lost = 2,
}

impl WatchState {
    pub fn code(self) -> &'static str {
        match self {
            WatchState::Active => "active",
            WatchState::Ancestor => "ancestor",
            WatchState::Lost => "lost",
        }
    }
    fn from_u8(v: u8) -> WatchState {
        match v {
            0 => WatchState::Active,
            1 => WatchState::Ancestor,
            _ => WatchState::Lost,
        }
    }
}

/// The `packages.list` watch, for the status snapshot.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum ListWatch {
    /// Not requested (no path given) or not started yet.
    Off = 0,
    /// Its directory is watched.
    Active = 1,
    /// It could not be set up or was lost; the lazy check in `Store::lookup` covers it.
    Unavailable = 2,
}

impl ListWatch {
    pub fn code(self) -> &'static str {
        match self {
            ListWatch::Off => "off",
            ListWatch::Active => "active",
            ListWatch::Unavailable => "unavailable",
        }
    }
    fn from_u8(v: u8) -> ListWatch {
        match v {
            1 => ListWatch::Active,
            2 => ListWatch::Unavailable,
            _ => ListWatch::Off,
        }
    }
}

/// Why the callback runs.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Trigger {
    /// Right after the watch was registered.
    Initial,
    /// A coalesced batch of events on `config.prop` or `packages.list`.
    Events,
    /// Events were lost (`IN_Q_OVERFLOW`) or the directory came back: read everything.
    Full,
}

/// Counters and state shared with the status writer. Updated only on events/transitions.
#[derive(Default)]
pub struct WatchStatus {
    mode: AtomicU8,
    watch_state: AtomicU8,
    list_watch: AtomicU8,
    pub coalesced_events_total: AtomicU64,
    pub overflow_total: AtomicU64,
    pub rewatch_total: AtomicU64,
    pub batches_total: AtomicU64,
    /// Every return from `poll()`: the idle tests read it to prove there is no timed wakeup.
    pub wakeups_total: AtomicU64,
    pub ignored_events_total: AtomicU64,
    pub interrupted_total: AtomicU64,
    /// Sanitized reason of a watcher failure ("inotify_init", "watch_add", "poll", "read").
    last_error: AtomicU8,
}

const ERR_INIT: u8 = 1;
const ERR_WATCH: u8 = 2;
const ERR_POLL: u8 = 3;
const ERR_READ: u8 = 4;

impl WatchStatus {
    pub fn mode(&self) -> Mode {
        Mode::from_u8(self.mode.load(Ordering::SeqCst))
    }
    pub fn watch_state(&self) -> WatchState {
        WatchState::from_u8(self.watch_state.load(Ordering::SeqCst))
    }
    pub fn list_watch(&self) -> ListWatch {
        ListWatch::from_u8(self.list_watch.load(Ordering::SeqCst))
    }
    fn set_list_watch(&self, l: ListWatch) {
        self.list_watch.store(l as u8, Ordering::SeqCst);
    }
    pub fn last_error(&self) -> Option<&'static str> {
        match self.last_error.load(Ordering::SeqCst) {
            ERR_INIT => Some("inotify_init"),
            ERR_WATCH => Some("watch_add"),
            ERR_POLL => Some("poll"),
            ERR_READ => Some("read"),
            _ => None,
        }
    }
    fn set_mode(&self, m: Mode) {
        self.mode.store(m as u8, Ordering::SeqCst);
    }
    fn set_watch_state(&self, w: WatchState) {
        self.watch_state.store(w as u8, Ordering::SeqCst);
    }
    fn set_error(&self, e: u8) {
        self.last_error.store(e, Ordering::SeqCst);
    }
    /// The watcher never started (inotify unavailable).
    fn mark_degraded(&self) {
        self.set_mode(Mode::Degraded);
        self.set_watch_state(WatchState::Lost);
        self.set_error(ERR_INIT);
    }
}

/// Callbacks the watcher drives. `on_batch` reconciles and publishes; `on_failure` switches
/// the daemon to per-request reads. Both run on the watcher thread.
pub struct Hooks {
    pub on_batch: Box<dyn Fn(Trigger) + Send>,
    pub on_failure: Box<dyn Fn() + Send>,
}

/// A running watcher: stop it with [`Watcher::stop_and_join`].
pub struct Watcher {
    stop: Arc<OwnedFd>,
    handle: Option<JoinHandle<()>>,
    #[cfg(test)]
    inject: OwnedFd,
}

fn cvt(r: libc::c_int) -> io::Result<libc::c_int> {
    if r < 0 {
        Err(io::Error::last_os_error())
    } else {
        Ok(r)
    }
}

/// Real inotify initialisation; tests substitute a failing one.
pub fn inotify_init() -> io::Result<OwnedFd> {
    let fd = cvt(unsafe { libc::inotify_init1(libc::IN_NONBLOCK | libc::IN_CLOEXEC) })?;
    Ok(unsafe { OwnedFd::from_raw_fd(fd) })
}

fn eventfd() -> io::Result<OwnedFd> {
    let fd = cvt(unsafe { libc::eventfd(0, libc::EFD_CLOEXEC | libc::EFD_NONBLOCK) })?;
    Ok(unsafe { OwnedFd::from_raw_fd(fd) })
}

fn signal_eventfd(fd: RawFd) {
    let one: u64 = 1;
    unsafe {
        libc::write(fd, &one as *const u64 as *const libc::c_void, 8);
    }
}

impl Watcher {
    /// Signals the thread (which wakes from its blocking `poll()`) and joins it, waiting at
    /// most `timeout`. Returns whether the thread finished in time.
    pub fn stop_and_join(mut self, timeout: Duration) -> bool {
        signal_eventfd(self.stop.as_raw_fd());
        let Some(handle) = self.handle.take() else {
            return true;
        };
        let deadline = Instant::now() + timeout;
        while !handle.is_finished() {
            if Instant::now() >= deadline {
                return false;
            }
            thread::sleep(Duration::from_millis(5));
        }
        handle.join().is_ok()
    }

    /// Test hook: the watcher thread, to interrupt its poll with a signal.
    #[cfg(test)]
    pub fn pthread(&self) -> libc::pthread_t {
        use std::os::unix::thread::JoinHandleExt;
        self.handle
            .as_ref()
            .map(|h| h.as_pthread_t() as libc::pthread_t)
            .unwrap_or(0)
    }

    /// Test hook: feed raw inotify-format bytes through the same parser as real events.
    #[cfg(test)]
    pub fn inject(&self, bytes: &[u8]) {
        unsafe {
            libc::write(
                self.inject.as_raw_fd(),
                bytes.as_ptr() as *const libc::c_void,
                bytes.len(),
            );
        }
    }
}

/// Starts the watcher thread for `config` and, when given, `packages_list`. `status` is shared
/// with the status writer. On an inotify failure no thread starts, `status` says `degraded` and
/// `on_failure` runs at once.
pub fn spawn(
    config: PathBuf,
    packages_list: Option<PathBuf>,
    hooks: Hooks,
    status: Arc<WatchStatus>,
) -> Option<Watcher> {
    spawn_with(config, packages_list, hooks, status, inotify_init)
}

pub fn spawn_with(
    config: PathBuf,
    packages_list: Option<PathBuf>,
    hooks: Hooks,
    status: Arc<WatchStatus>,
    init: fn() -> io::Result<OwnedFd>,
) -> Option<Watcher> {
    let (ino, stop) = match (init(), eventfd()) {
        (Ok(i), Ok(s)) => (i, Arc::new(s)),
        _ => {
            status.mark_degraded();
            (hooks.on_failure)();
            return None;
        }
    };
    #[cfg(test)]
    let (inject_r, inject_w) = {
        let mut fds = [0; 2];
        unsafe { libc::pipe2(fds.as_mut_ptr(), libc::O_CLOEXEC | libc::O_NONBLOCK) };
        unsafe { (OwnedFd::from_raw_fd(fds[0]), OwnedFd::from_raw_fd(fds[1])) }
    };
    let st = Arc::clone(&status);
    let stop_t = Arc::clone(&stop);
    let config_dir = config
        .parent()
        .map(Path::to_path_buf)
        .unwrap_or_else(|| PathBuf::from("/"));
    let config_name = config
        .file_name()
        .map(|n| n.as_bytes().to_vec())
        .unwrap_or_default();
    let list = packages_list.and_then(|p| {
        let name = p.file_name()?.as_bytes().to_vec();
        let dir = p.parent()?.to_path_buf();
        Some(ListTarget { dir, name })
    });
    // 256 KiB like the daemon's other own threads (utils::DAEMON_THREAD_STACK): this loop
    // reads and parses one small file and never runs module code.
    let spawned = thread::Builder::new()
        .name("zygiskd-cfgwatch".into())
        .stack_size(256 * 1024)
        .spawn(move || {
            let mut w = Loop {
                ino,
                config_dir,
                config_name,
                dir_wd: -1,
                anc_wd: -1,
                anc_next: Vec::new(),
                list,
                list_ino: None,
                list_wd: -1,
                init,
                status: st,
                #[cfg(test)]
                inject: inject_r,
            };
            w.run(stop_t.as_raw_fd(), &hooks);
        });
    match spawned {
        Ok(h) => Some(Watcher {
            stop,
            handle: Some(h),
            #[cfg(test)]
            inject: inject_w,
        }),
        Err(_) => {
            status.mark_degraded();
            None
        }
    }
}

struct Loop {
    ino: OwnedFd,
    config_dir: PathBuf,
    config_name: Vec<u8>,
    dir_wd: i32,
    anc_wd: i32,
    /// Name of the ancestor's child on the way to `config_dir`.
    anc_next: Vec<u8>,
    /// `packages.list`, watched on its own inotify descriptor (`list_ino`).
    list: Option<ListTarget>,
    list_ino: Option<OwnedFd>,
    list_wd: i32,
    init: fn() -> io::Result<OwnedFd>,
    status: Arc<WatchStatus>,
    #[cfg(test)]
    inject: OwnedFd,
}

struct ListTarget {
    dir: PathBuf,
    name: Vec<u8>,
}

/// What a parsed batch of raw events asks for.
#[derive(Default, Debug, PartialEq, Eq)]
pub struct Actions {
    pub relevant: u64,
    pub ignored: u64,
    pub overflow: bool,
    pub rewatch: bool,
}

/// Parses a buffer of `struct inotify_event` records (variable length) and classifies them
/// for the watch descriptors given. Pure: used by the thread and by the tests.
pub fn classify(
    buf: &[u8],
    dir_wd: i32,
    anc_wd: i32,
    config_name: &[u8],
    anc_next: &[u8],
) -> Actions {
    let mut a = Actions::default();
    let head = std::mem::size_of::<libc::inotify_event>();
    let mut off = 0;
    while off + head <= buf.len() {
        // SAFETY: bounds checked above; read_unaligned copes with any alignment.
        let ev: libc::inotify_event =
            unsafe { std::ptr::read_unaligned(buf[off..].as_ptr() as *const libc::inotify_event) };
        let len = ev.len as usize;
        let end = off + head + len;
        if end > buf.len() {
            break; // a truncated record: ignore the rest
        }
        let raw = &buf[off + head..end];
        let name = &raw[..raw.iter().position(|&b| b == 0).unwrap_or(raw.len())];
        off = end;

        if ev.mask & libc::IN_Q_OVERFLOW != 0 {
            a.overflow = true;
            a.rewatch = true;
            continue;
        }
        if ev.wd == dir_wd && dir_wd >= 0 {
            if ev.mask & SELF_GONE != 0 {
                a.rewatch = true;
            } else if name == config_name && ev.mask & FILE_EVENTS != 0 {
                a.relevant += 1;
            } else {
                a.ignored += 1;
            }
        } else if ev.wd == anc_wd && anc_wd >= 0 {
            // The ancestor went away, or the next directory on the way appeared.
            let appeared = name == anc_next && ev.mask & (libc::IN_CREATE | libc::IN_MOVED_TO) != 0;
            if ev.mask & SELF_GONE != 0 || appeared {
                a.rewatch = true;
            } else {
                a.ignored += 1;
            }
        } else {
            a.ignored += 1; // a descriptor we already removed
        }
    }
    a
}

/// Classifies records from the `packages.list` descriptor. `rewatch` here means that watch
/// is gone (its directory was deleted or moved, or the kernel dropped it).
pub fn classify_list(buf: &[u8], list_wd: i32, list_name: &[u8]) -> Actions {
    let mut a = Actions::default();
    let head = std::mem::size_of::<libc::inotify_event>();
    let mut off = 0;
    while off + head <= buf.len() {
        // SAFETY: bounds checked above; read_unaligned copes with any alignment.
        let ev: libc::inotify_event =
            unsafe { std::ptr::read_unaligned(buf[off..].as_ptr() as *const libc::inotify_event) };
        let end = off + head + ev.len as usize;
        if end > buf.len() {
            break;
        }
        let raw = &buf[off + head..end];
        let name = &raw[..raw.iter().position(|&b| b == 0).unwrap_or(raw.len())];
        off = end;
        if ev.mask & libc::IN_Q_OVERFLOW != 0 {
            a.overflow = true;
        } else if ev.wd != list_wd || list_wd < 0 {
            a.ignored += 1;
        } else if ev.mask & SELF_GONE != 0 {
            a.rewatch = true;
        } else if name == list_name && ev.mask & FILE_EVENTS != 0 {
            a.relevant += 1;
        } else {
            a.ignored += 1;
        }
    }
    a
}

fn add_watch(fd: RawFd, path: &Path, mask: u32) -> io::Result<i32> {
    let c = CString::new(path.as_os_str().as_bytes())
        .map_err(|_| io::Error::from(io::ErrorKind::InvalidInput))?;
    cvt(unsafe { libc::inotify_add_watch(fd, c.as_ptr(), mask) })
}

impl Loop {
    /// (Re)builds the watches: the directory if it exists, else the nearest ancestor.
    fn establish(&mut self) -> bool {
        let fd = self.ino.as_raw_fd();
        for wd in [self.dir_wd, self.anc_wd] {
            if wd >= 0 {
                unsafe { libc::inotify_rm_watch(fd, wd as _) };
            }
        }
        self.dir_wd = -1;
        self.anc_wd = -1;
        self.anc_next.clear();
        match add_watch(fd, &self.config_dir, DIR_MASK) {
            Ok(wd) => {
                self.dir_wd = wd;
                self.status.set_watch_state(WatchState::Active);
                return true;
            }
            Err(e)
                if e.raw_os_error() == Some(libc::ENOENT)
                    || e.raw_os_error() == Some(libc::ENOTDIR) => {}
            Err(_) => {
                self.status.set_watch_state(WatchState::Lost);
                self.status.set_error(ERR_WATCH);
                return false;
            }
        }
        let mut child: &Path = &self.config_dir;
        while let Some(parent) = child.parent() {
            if let Ok(wd) = add_watch(fd, parent, ANCESTOR_MASK) {
                // The child may have appeared between the failed add and this one.
                if child.is_dir() {
                    unsafe { libc::inotify_rm_watch(fd, wd as _) };
                    return self.establish();
                }
                self.anc_wd = wd;
                self.anc_next = child
                    .file_name()
                    .map(OsStr::as_bytes)
                    .unwrap_or_default()
                    .to_vec();
                self.status.set_watch_state(WatchState::Ancestor);
                return true;
            }
            child = parent;
        }
        self.status.set_watch_state(WatchState::Lost);
        self.status.set_error(ERR_WATCH);
        false
    }

    /// Sets up the `packages.list` watch if requested and not running. Best effort: on any
    /// failure it stays off and says `unavailable`.
    fn arm_list(&mut self) {
        let Some(target) = &self.list else {
            return;
        };
        if self.list_ino.is_some() {
            return;
        }
        let armed = (self.init)().ok().and_then(|fd| {
            add_watch(fd.as_raw_fd(), &target.dir, LIST_DIR_MASK)
                .ok()
                .map(|wd| (fd, wd))
        });
        match armed {
            Some((fd, wd)) => {
                self.list_ino = Some(fd);
                self.list_wd = wd;
                self.status.set_list_watch(ListWatch::Active);
            }
            None => self.drop_list(),
        }
    }

    fn drop_list(&mut self) {
        self.list_ino = None;
        self.list_wd = -1;
        self.status.set_list_watch(ListWatch::Unavailable);
    }

    fn run(&mut self, stop_fd: RawFd, hooks: &Hooks) {
        if !self.establish() {
            self.status.set_mode(Mode::Error);
            (hooks.on_failure)();
            return;
        }
        self.arm_list();
        self.status.set_mode(Mode::Inotify);
        // The watch is registered first, then the first read: a change in between is queued.
        (hooks.on_batch)(Trigger::Initial);

        let mut buf = vec![0u8; 16 * 1024];
        let mut pending: Option<(Instant, Instant, Trigger)> = None;
        loop {
            let timeout_ms: libc::c_int = match pending {
                None => -1,
                Some((first, last, _)) => {
                    let due = (last + DEBOUNCE).min(first + MAX_DELAY);
                    // Rounded UP to whole milliseconds: truncated, the last fraction of every
                    // debounce became a 0 ms poll() spinning until `due` (~2000 wakeups a save).
                    due.saturating_duration_since(Instant::now())
                        .as_micros()
                        .div_ceil(1000)
                        .min(i32::MAX as u128) as libc::c_int
                }
            };
            let mut fds = vec![
                libc::pollfd {
                    fd: self.ino.as_raw_fd(),
                    events: libc::POLLIN,
                    revents: 0,
                },
                libc::pollfd {
                    fd: stop_fd,
                    events: libc::POLLIN,
                    revents: 0,
                },
            ];
            let list_idx = self.list_ino.as_ref().map(|fd| {
                fds.push(libc::pollfd {
                    fd: fd.as_raw_fd(),
                    events: libc::POLLIN,
                    revents: 0,
                });
                fds.len() - 1
            });
            #[cfg(test)]
            let inject_idx = {
                fds.push(libc::pollfd {
                    fd: self.inject.as_raw_fd(),
                    events: libc::POLLIN,
                    revents: 0,
                });
                fds.len() - 1
            };
            let r = unsafe { libc::poll(fds.as_mut_ptr(), fds.len() as libc::nfds_t, timeout_ms) };
            self.status.wakeups_total.fetch_add(1, Ordering::Relaxed);
            if r < 0 {
                if io::Error::last_os_error().raw_os_error() == Some(libc::EINTR) {
                    self.status
                        .interrupted_total
                        .fetch_add(1, Ordering::Relaxed);
                    continue;
                }
                self.fail(ERR_POLL, hooks);
                return;
            }
            if fds[1].revents != 0 {
                self.status.set_mode(Mode::Stopped);
                return;
            }
            if fds[0].revents & (libc::POLLERR | libc::POLLHUP | libc::POLLNVAL) != 0 {
                self.fail(ERR_POLL, hooks);
                return;
            }
            let mut acts = Actions::default();
            if fds[0].revents & libc::POLLIN != 0 {
                match self.drain(self.ino.as_raw_fd(), &mut buf) {
                    Ok(a) => acts = a,
                    Err(()) => {
                        self.fail(ERR_READ, hooks);
                        return;
                    }
                }
            }
            let mut list_acts = Actions::default();
            if let Some(i) = list_idx {
                let rev = fds[i].revents;
                if rev & (libc::POLLERR | libc::POLLHUP | libc::POLLNVAL) != 0 {
                    self.drop_list();
                } else if rev & libc::POLLIN != 0 {
                    let fd = self.list_ino.as_ref().map(AsRawFd::as_raw_fd).unwrap_or(-1);
                    match drain_with(fd, &mut buf, |b| {
                        classify_list(b, self.list_wd, self.list_name())
                    }) {
                        Ok(a) => list_acts = a,
                        Err(()) => self.drop_list(),
                    }
                }
            }
            #[cfg(test)]
            if fds[inject_idx].revents & libc::POLLIN != 0 {
                let fd = self.inject.as_raw_fd();
                if let Ok(a) = self.drain(fd, &mut buf) {
                    acts.relevant += a.relevant;
                    acts.ignored += a.ignored;
                    acts.overflow |= a.overflow;
                    acts.rewatch |= a.rewatch;
                }
            }
            if list_acts.rewatch {
                // The directory of packages.list went away (never on a phone): one attempt to
                // watch it again, else the lazy check covers it.
                self.status.rewatch_total.fetch_add(1, Ordering::Relaxed);
                self.list_ino = None;
                self.arm_list();
            }
            // A lost list event only means a full reconcile; the config watches stay valid.
            acts.relevant += list_acts.relevant;
            acts.ignored += list_acts.ignored;
            let list_full = list_acts.overflow || list_acts.rewatch;
            self.status
                .ignored_events_total
                .fetch_add(acts.ignored, Ordering::Relaxed);
            let now = Instant::now();
            if acts.overflow || list_acts.overflow {
                self.status.overflow_total.fetch_add(1, Ordering::Relaxed);
            }
            if acts.rewatch {
                self.status.rewatch_total.fetch_add(1, Ordering::Relaxed);
                if !self.establish() {
                    self.fail(ERR_WATCH, hooks);
                    return;
                }
                if self.list_ino.is_none() {
                    self.arm_list();
                }
            }
            if acts.relevant > 0 || acts.overflow || acts.rewatch || list_full {
                self.status
                    .coalesced_events_total
                    .fetch_add(acts.relevant, Ordering::Relaxed);
                let trig = if acts.overflow || acts.rewatch || list_full {
                    Trigger::Full
                } else {
                    Trigger::Events
                };
                pending = Some(match pending {
                    None => (now, now, trig),
                    Some((first, _, t)) => (first, now, if t == Trigger::Full { t } else { trig }),
                });
            }
            // (no let-chain: the crate's MSRV is 1.85)
            if let Some((first, last, trig)) = pending {
                if now >= last + DEBOUNCE || now >= first + MAX_DELAY {
                    pending = None;
                    self.status.batches_total.fetch_add(1, Ordering::Relaxed);
                    (hooks.on_batch)(trig);
                }
            }
        }
    }

    /// Reads every queued record (non-blocking) and classifies them.
    fn drain(&self, fd: RawFd, buf: &mut [u8]) -> Result<Actions, ()> {
        drain_with(fd, buf, |b| {
            classify(
                b,
                self.dir_wd,
                self.anc_wd,
                &self.config_name,
                &self.anc_next,
            )
        })
    }

    fn list_name(&self) -> &[u8] {
        self.list
            .as_ref()
            .map(|t| t.name.as_slice())
            .unwrap_or_default()
    }

    fn fail(&self, code: u8, hooks: &Hooks) {
        self.status.set_error(code);
        self.status.set_watch_state(WatchState::Lost);
        self.status.set_mode(Mode::Error);
        (hooks.on_failure)();
    }
}

/// Reads every queued record from `fd` (non-blocking) and classifies each buffer with `f`.
fn drain_with(fd: RawFd, buf: &mut [u8], f: impl Fn(&[u8]) -> Actions) -> Result<Actions, ()> {
    let mut total = Actions::default();
    loop {
        let n = unsafe { libc::read(fd, buf.as_mut_ptr() as *mut libc::c_void, buf.len()) };
        if n < 0 {
            match io::Error::last_os_error().raw_os_error() {
                Some(libc::EAGAIN) => return Ok(total),
                Some(libc::EINTR) => continue,
                _ => return Err(()),
            }
        }
        if n == 0 {
            return Ok(total);
        }
        let a = f(&buf[..n as usize]);
        total.relevant += a.relevant;
        total.ignored += a.ignored;
        total.overflow |= a.overflow;
        total.rewatch |= a.rewatch;
    }
}

/// The status snapshot as `key=value` lines. Counts and fixed codes only: never a package
/// name, a config value or a path.
pub fn render_status(w: &WatchStatus, s: &crate::exclude::Stats, generation: u64) -> String {
    let mut out = String::with_capacity(512);
    let mut kv = |k: &str, v: &dyn std::fmt::Display| {
        out.push_str(k);
        out.push('=');
        out.push_str(&v.to_string());
        out.push('\n');
    };
    kv("schema", &1);
    kv("watcher_mode", &w.mode().code());
    kv("watcher_watch_state", &w.watch_state().code());
    kv("app_list_watch", &w.list_watch().code());
    kv("reload_total", &s.reload_total);
    kv("reload_success", &s.reload_success);
    kv("reload_unchanged", &s.reload_unchanged);
    kv("reload_error", &s.reload_error);
    kv(
        "coalesced_events_total",
        &w.coalesced_events_total.load(Ordering::Relaxed),
    );
    kv("overflow_total", &w.overflow_total.load(Ordering::Relaxed));
    kv("rewatch_total", &w.rewatch_total.load(Ordering::Relaxed));
    kv(
        "last_result",
        &s.last_result.map(|r| r.code()).unwrap_or("none"),
    );
    let last_error = match (s.last_result, s.last_error, w.last_error()) {
        (Some(crate::exclude::Reconcile::Error(e)), _, _) => e.code(),
        (_, _, Some(we)) if w.mode() != Mode::Inotify => we,
        _ => "none",
    };
    kv("last_error", &last_error);
    match s.last_reload_ms {
        Some(ms) => kv("last_reload_monotonic_ms", &ms),
        None => kv("last_reload_monotonic_ms", &"none"),
    }
    kv("generation", &generation);
    out
}
