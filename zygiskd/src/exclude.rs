// src/exclude.rs

//! Per-app module exclusion list, managed from the WebUI.
//!
//! The WebUI stores two keys in `config.prop`:
//! - `exclude_apps=<pkg>,<pkg>,...`: packages that must not load any Zygisk module.
//! - `exclude_unmount=0|1`: whether excluded apps also get their module mounts reverted
//!   (defaults to enabled when the key is absent).
//!
//! Only regular application uids can ever match, so system_server and the system uids
//! are never affected, whatever the file contains.
//!
//! # Reload contract (KriZygisk)
//!
//! A reload is a transaction: the file is read (size-bounded), checked (UTF-8, no NUL,
//! every non-comment line `key=value`, valid package names, `exclude_unmount` 0 or 1) and the
//! app ids are resolved from `packages.list` *before* anything replaces the active snapshot.
//! - Any failure keeps the last-known-good snapshot, does not raise the generation and is
//!   reported as a sanitized error code (never the file's contents or a package name).
//! - A missing `config.prop` is a valid state: no exclusions, `exclude_unmount=1`. That is
//!   what a first start sees, and an intentional delete reads the same way. A WebUI save is
//!   an atomic rename, which never leaves the name missing, and the watcher only reconciles
//!   after a quiet period, so an in-flight save is not mistaken for a delete.
//! - `exclude_apps=` with an empty list is a deliberate clear, not an error.
//! - The generation rises only when the effective answer changes (the package set, the
//!   unmount switch or the resolved app ids); rewriting the same content changes nothing.
//!
//! The lazy check in [`Store::lookup`] stays: the watcher also watches `packages.list` and
//! reconciles on its changes, but that watch is best effort and debounced, so the lazy check
//! still notices a changed `packages.list` on a cache miss when the watch is unavailable or
//! its batch is not due yet, and it is the per-request fallback when the watcher is down.

use log::{debug, warn};
use std::collections::{HashMap, HashSet};
use std::fs;
use std::io::{ErrorKind as IoKind, Read};
use std::os::unix::fs::MetadataExt;
use std::path::PathBuf;
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::{Mutex, OnceLock};

pub const CONFIG_PATH: &str = "/data/system_de/nyazygisk/config.prop";
pub const PACKAGES_LIST_PATH: &str = "/data/system/packages.list";

/// Upper bound for `config.prop`; a WebUI-written file is a few kilobytes.
pub const MAX_CONFIG_BYTES: u64 = 512 * 1024;
/// Upper bound for `packages.list`; a phone with thousands of packages stays far below it.
const MAX_PACKAGES_LIST_BYTES: u64 = 32 * 1024 * 1024;
const MAX_PACKAGE_NAME: usize = 255;

const PER_USER_RANGE: u32 = 100_000;
const AID_APP_START: u32 = 10_000;
const AID_APP_END: u32 = 19_999;

/// Why a reload was refused. Only these codes ever leave this module.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum LoadError {
    Io,
    Permission,
    TooLarge,
    NotUtf8,
    Nul,
    Malformed,
    BadPackage,
    BadValue,
    PackagesList,
}

impl LoadError {
    pub fn code(self) -> &'static str {
        match self {
            LoadError::Io => "io",
            LoadError::Permission => "permission",
            LoadError::TooLarge => "too_large",
            LoadError::NotUtf8 => "not_utf8",
            LoadError::Nul => "nul",
            LoadError::Malformed => "malformed",
            LoadError::BadPackage => "bad_package",
            LoadError::BadValue => "bad_value",
            LoadError::PackagesList => "packages_list",
        }
    }
}

/// The parsed, validated content of `config.prop` that this module acts on.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Config {
    pub packages: HashSet<String>,
    pub unmount: bool,
}

impl Default for Config {
    fn default() -> Self {
        Config {
            packages: HashSet::new(),
            unmount: true,
        }
    }
}

fn valid_package(name: &str) -> bool {
    !name.is_empty()
        && name.len() <= MAX_PACKAGE_NAME
        && name
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || b == b'.' || b == b'_')
}

/// Parses `config.prop` strictly. Unknown keys belong to other components and are skipped,
/// but every non-empty, non-comment line must still be `key=value`, so a write cut short
/// in the middle of a line is refused instead of half-applied.
pub fn parse_config(bytes: &[u8]) -> Result<Config, LoadError> {
    if bytes.len() as u64 > MAX_CONFIG_BYTES {
        return Err(LoadError::TooLarge);
    }
    if bytes.contains(&0) {
        return Err(LoadError::Nul);
    }
    let text = std::str::from_utf8(bytes).map_err(|_| LoadError::NotUtf8)?;
    let mut config = Config::default();
    for line in text.split('\n') {
        let line = line.trim();
        if line.is_empty() || line.starts_with('#') {
            continue;
        }
        let Some((key, value)) = line.split_once('=') else {
            return Err(LoadError::Malformed);
        };
        let key = key.trim();
        if key.is_empty() {
            return Err(LoadError::Malformed);
        }
        match key {
            "exclude_apps" => {
                let mut packages = HashSet::new();
                for p in value.split(',').map(str::trim).filter(|p| !p.is_empty()) {
                    if !valid_package(p) {
                        return Err(LoadError::BadPackage);
                    }
                    packages.insert(p.to_owned());
                }
                config.packages = packages;
            }
            "exclude_unmount" => {
                config.unmount = match value.trim() {
                    "0" => false,
                    "1" => true,
                    _ => return Err(LoadError::BadValue),
                };
            }
            _ => {}
        }
    }
    Ok(config)
}

enum ReadOutcome {
    Missing,
    Loaded(Config),
}

fn io_error(e: &std::io::Error) -> LoadError {
    match e.kind() {
        IoKind::PermissionDenied => LoadError::Permission,
        _ => LoadError::Io,
    }
}

fn read_bounded(path: &PathBuf, limit: u64) -> Result<Option<Vec<u8>>, (LoadError, bool)> {
    let file = match fs::File::open(path) {
        Ok(f) => f,
        Err(e) if e.kind() == IoKind::NotFound => return Ok(None),
        Err(e) => return Err((io_error(&e), false)),
    };
    let mut bytes = Vec::new();
    match file.take(limit + 1).read_to_end(&mut bytes) {
        Ok(_) if bytes.len() as u64 > limit => Err((LoadError::TooLarge, true)),
        Ok(_) => Ok(Some(bytes)),
        Err(e) => Err((io_error(&e), false)),
    }
}

fn read_config(path: &PathBuf) -> Result<ReadOutcome, LoadError> {
    match read_bounded(path, MAX_CONFIG_BYTES) {
        Ok(None) => Ok(ReadOutcome::Missing),
        Ok(Some(bytes)) => parse_config(&bytes).map(ReadOutcome::Loaded),
        Err((e, _)) => Err(e),
    }
}

fn resolve_app_ids(packages: &HashSet<String>, list: &PathBuf) -> Result<HashSet<u32>, LoadError> {
    if packages.is_empty() {
        return Ok(HashSet::new());
    }
    let bytes = match read_bounded(list, MAX_PACKAGES_LIST_BYTES) {
        Ok(Some(b)) => b,
        Ok(None) | Err(_) => return Err(LoadError::PackagesList),
    };
    let text = String::from_utf8_lossy(&bytes);

    // packages.list line: "<package> <uid> <debuggable> <dataDir> <seinfo> <gids>".
    // Packages sharing one uid are either all excluded or none is, so that excluding one
    // app can never silently strip modules from an unrelated one.
    let mut by_app_id: HashMap<u32, (usize, usize)> = HashMap::new();
    for line in text.lines() {
        let mut fields = line.split_whitespace();
        let (Some(name), Some(uid)) = (fields.next(), fields.next()) else {
            continue;
        };
        let Ok(uid) = uid.parse::<u32>() else {
            continue;
        };
        let app_id = uid % PER_USER_RANGE;
        if !(AID_APP_START..=AID_APP_END).contains(&app_id) {
            continue;
        }
        let entry = by_app_id.entry(app_id).or_insert((0, 0));
        entry.0 += 1;
        if packages.contains(name) {
            entry.1 += 1;
        }
    }
    Ok(by_app_id
        .into_iter()
        .filter(|(_, (total, excluded))| *excluded > 0 && total == excluded)
        .map(|(app_id, _)| app_id)
        .collect())
}

fn monotonic_ms() -> Option<u64> {
    let mut ts = libc::timespec {
        tv_sec: 0,
        tv_nsec: 0,
    };
    // SAFETY: a valid out-pointer for clock_gettime.
    if unsafe { libc::clock_gettime(libc::CLOCK_MONOTONIC, &mut ts) } != 0 {
        return None;
    }
    Some(ts.tv_sec as u64 * 1000 + ts.tv_nsec as u64 / 1_000_000)
}

/// Identity of a file version for the cheap lazy check: inode, size and both times. Not the
/// proof of a change - a reload still compares the parsed content - only the gate that keeps
/// a lookup from re-reading two unchanged files.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
struct Fingerprint {
    dev: u64,
    ino: u64,
    size: u64,
    mtime_ns: i128,
    ctime_ns: i128,
}

fn fingerprint(path: &PathBuf) -> Option<Fingerprint> {
    fs::metadata(path).ok().map(|m| Fingerprint {
        dev: m.dev(),
        ino: m.ino(),
        size: m.size(),
        mtime_ns: m.mtime() as i128 * 1_000_000_000 + m.mtime_nsec() as i128,
        ctime_ns: m.ctime() as i128 * 1_000_000_000 + m.ctime_nsec() as i128,
    })
}

#[derive(Clone, Debug, Default, PartialEq, Eq)]
struct Snapshot {
    config: Config,
    app_ids: HashSet<u32>,
}

/// Outcome of one reconcile.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Reconcile {
    /// First successful read; the snapshot is published.
    Initial,
    /// The effective answer changed; the generation rose.
    Applied,
    /// Read and checked, same answer; nothing published.
    Unchanged,
    /// Refused; the last-known-good snapshot stays.
    Error(LoadError),
    /// Lazy path only: neither file changed since the last read, nothing was read.
    Skipped,
}

impl Reconcile {
    pub fn code(self) -> &'static str {
        match self {
            Reconcile::Initial => "initial",
            Reconcile::Applied => "applied",
            Reconcile::Unchanged => "unchanged",
            Reconcile::Error(_) => "error",
            Reconcile::Skipped => "unchanged",
        }
    }
    /// Whether a cached answer may now be stale.
    pub fn changed(self) -> bool {
        matches!(self, Reconcile::Initial | Reconcile::Applied)
    }
}

/// Counters for the status snapshot. Counts only; no file content.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    pub reload_total: u64,
    pub reload_success: u64,
    pub reload_unchanged: u64,
    pub reload_error: u64,
    pub last_result: Option<Reconcile>,
    pub last_error: Option<LoadError>,
    /// `CLOCK_MONOTONIC` milliseconds of the last real reload.
    pub last_reload_ms: Option<u64>,
}

struct State {
    initialized: bool,
    active: Snapshot,
    config_fp: Option<Fingerprint>,
    list_fp: Option<Fingerprint>,
    /// Fingerprint of a config version that failed, so a lookup does not retry it each time.
    failed_fp: Option<Option<Fingerprint>>,
    stats: Stats,
}

/// One exclusion store: the active snapshot, its generation and the reload counters.
pub struct Store {
    config: PathBuf,
    packages_list: PathBuf,
    state: Mutex<State>,
    generation: AtomicU64,
    /// Set when the watcher is not running: every lookup then re-reads (per request).
    degraded: AtomicBool,
}

/// A lookup answer together with the generation it was computed from.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Lookup {
    pub unmount: Option<bool>,
    pub generation: u64,
    /// What this lookup's own check did (lazy path, or the per-request read while the
    /// watcher is down). `result.changed()`: cached answers are stale now.
    pub result: Reconcile,
}

impl Store {
    pub fn new(config: PathBuf, packages_list: PathBuf) -> Self {
        Store {
            config,
            packages_list,
            state: Mutex::new(State {
                initialized: false,
                active: Snapshot::default(),
                config_fp: None,
                list_fp: None,
                failed_fp: None,
                stats: Stats::default(),
            }),
            generation: AtomicU64::new(0),
            degraded: AtomicBool::new(false),
        }
    }

    /// The generation of the active snapshot; rises on every effective change.
    pub fn generation(&self) -> u64 {
        self.generation.load(Ordering::SeqCst)
    }

    pub fn stats(&self) -> Stats {
        self.state.lock().unwrap().stats
    }

    pub fn set_degraded(&self, on: bool) {
        self.degraded.store(on, Ordering::SeqCst);
    }

    pub fn degraded(&self) -> bool {
        self.degraded.load(Ordering::SeqCst)
    }

    /// A full reconcile: always reads the file (used by the watcher after an event batch).
    pub fn reconcile(&self) -> Reconcile {
        let mut st = self.state.lock().unwrap();
        self.reconcile_locked(&mut st, true)
    }

    fn reconcile_locked(&self, st: &mut State, force: bool) -> Reconcile {
        let cfg_fp = fingerprint(&self.config);
        let list_fp = if st.active.config.packages.is_empty() && st.initialized {
            st.list_fp
        } else {
            fingerprint(&self.packages_list)
        };
        if !force && st.initialized {
            let list_same = st.active.config.packages.is_empty() || list_fp == st.list_fp;
            if cfg_fp == st.config_fp && list_same {
                return Reconcile::Skipped;
            }
            if st.failed_fp == Some(cfg_fp) && list_same {
                return Reconcile::Skipped;
            }
        }

        st.stats.reload_total += 1;
        st.stats.last_reload_ms = monotonic_ms();
        let loaded = match read_config(&self.config) {
            Ok(ReadOutcome::Missing) => Ok(Config::default()),
            Ok(ReadOutcome::Loaded(c)) => Ok(c),
            Err(e) => Err(e),
        };
        let snapshot = loaded.and_then(|config| {
            let list_fp_now = fingerprint(&self.packages_list);
            resolve_app_ids(&config.packages, &self.packages_list)
                .map(|app_ids| (Snapshot { config, app_ids }, list_fp_now))
        });
        let result = match snapshot {
            Err(e) => {
                st.failed_fp = Some(cfg_fp);
                st.stats.reload_error += 1;
                st.stats.last_error = Some(e);
                warn!(
                    "exclude: reload refused ({}); keeping the last good list",
                    e.code()
                );
                Reconcile::Error(e)
            }
            Ok((snapshot, list_fp_now)) => {
                st.config_fp = cfg_fp;
                st.list_fp = list_fp_now;
                st.failed_fp = None;
                let result = if !st.initialized {
                    Reconcile::Initial
                } else if snapshot == st.active {
                    Reconcile::Unchanged
                } else {
                    Reconcile::Applied
                };
                st.initialized = true;
                if result == Reconcile::Unchanged {
                    st.stats.reload_unchanged += 1;
                } else {
                    st.stats.reload_success += 1;
                    st.active = snapshot;
                    // Published while the state lock is held: a reader that saw the old
                    // generation computed its answer from the old snapshot.
                    self.generation.fetch_add(1, Ordering::SeqCst);
                }
                debug!(
                    "exclude: {} ({} package(s), {} app id(s), unmount={})",
                    result.code(),
                    st.active.config.packages.len(),
                    st.active.app_ids.len(),
                    st.active.config.unmount
                );
                result
            }
        };
        st.stats.last_result = Some(result);
        result
    }

    /// Returns `Some(unmount)` when `uid` belongs to an excluded user app, with the
    /// generation the answer belongs to. Re-reads only what changed (or everything, per
    /// request, while the watcher is down).
    pub fn lookup(&self, uid: u32) -> Lookup {
        let app_id = uid % PER_USER_RANGE;
        if !(AID_APP_START..=AID_APP_END).contains(&app_id) {
            return Lookup {
                unmount: None,
                generation: self.generation(),
                result: Reconcile::Skipped,
            };
        }
        let mut st = self.state.lock().unwrap();
        let force = !st.initialized || self.degraded();
        let r = self.reconcile_locked(&mut st, force);
        let unmount = st
            .active
            .app_ids
            .contains(&app_id)
            .then_some(st.active.config.unmount);
        Lookup {
            unmount,
            generation: self.generation(),
            result: r,
        }
    }
}

static STORE: OnceLock<Store> = OnceLock::new();

/// The daemon's store for the real paths.
pub fn store() -> &'static Store {
    STORE.get_or_init(|| {
        Store::new(
            PathBuf::from(CONFIG_PATH),
            PathBuf::from(PACKAGES_LIST_PATH),
        )
    })
}

/// Returns `Some(unmount)` when `uid` belongs to an excluded user app.
pub fn lookup(uid: u32) -> Lookup {
    store().lookup(uid)
}

/// Generation of the daemon's active snapshot.
pub fn generation() -> u64 {
    store().generation()
}
