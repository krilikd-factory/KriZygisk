// src/zygiskd.rs

//! The core logic for the Zygisk daemon (`zygiskd`).
//!
//! This module is responsible for:
//! - Initializing paths and communication channels.
//! - Loading Zygisk modules from the designated directory.
//! - Listening on a Unix domain socket for requests from the Zygisk injector.
//! - Handling requests such as providing module libraries, querying process flags,
//!   and managing companion processes.

use crate::constants::{self, DaemonSocketAction, ProcessFlags, ZKSU_VERSION};
use crate::config_watch::{self, WatchStatus};
use crate::{cache_guard, crash_guard, exclude, kernel_hiding, settings};
use crate::mount::{MountNamespace, MountNamespaceManager};
use crate::utils::{self, UnixStreamExt};
use crate::{lp_select, pool, root_impl, zn_targets};
use anyhow::{Context as AnyhowContext, Result, bail};
use log::{debug, error, info, trace, warn};
use passfd::FdPassingExt;
use std::collections::HashMap;
use std::fs;
use std::io::Error;
use std::mem::size_of;
use std::os::fd::{AsRawFd, OwnedFd, RawFd};
use std::os::unix::process::CommandExt;
use std::{
    os::unix::net::{UnixListener, UnixStream},
    path::{Path, PathBuf},
    process::{Child, Command},
    sync::{
        atomic::{fence, AtomicBool, AtomicU8, Ordering},
        mpsc, Arc, Mutex, OnceLock, RwLock,
    },
    thread,
    time::Duration,
};

const AID_SYSTEM: u32 = 1000;
/// Workers kept when idle (they block with no timeout), and the most a burst may use. Every
/// request is short (3 s I/O timeout), and a second one arriving while the first is served
/// starts a worker at once, so one parked worker is enough.
const WORKER_POOL_MIN: usize = 1;
const WORKER_POOL_SIZE: usize = 16;
/// An extra worker leaves after this long without work.
const WORKER_IDLE_TIMEOUT: Duration = Duration::from_secs(30);
const WORKER_QUEUE_CAPACITY: usize = 128;
const IPC_IO_TIMEOUT: Duration = Duration::from_secs(3);
const COMPANION_HANDSHAKE_TIMEOUT: Duration = Duration::from_secs(5);
/// memfd names of the libraries handed to the loader. /proc/<pid>/maps shows a system-loaded
/// module as "/memfd:<name> (deleted)", so the names are neutral; the loader scrubs by the
/// same strings (loader/src/include/zkd_misc.h, ZKD_*_MEMFD_NAME): change both together.
const ZYGISK_MODULE_MEMFD_NAME: &str = "runtime-ext";
const ZN_MODULE_MEMFD_NAME: &str = "native-ext";
/// memfd name of the shared process-flag cache.
const SHM_MEMFD_NAME: &str = "gfxstats-cache";

/// Represents a loaded Zygisk module.
struct Module {
    name: String,
    lib_fd: OwnedFd,
    /// A handle to the module's companion process socket, if it exists and is running.
    companion: Mutex<Option<UnixStream>>,
}

/// The shared context for the daemon, containing all loaded modules and a mount namespace manager
struct AppContext {
    /// The live module snapshot, replaced wholesale by `RefreshModules`.
    ///
    /// Under a temp root the daemon outlives module promotions, hot installs and whole
    /// root sessions, so the set it serves has to be replaceable. Handing each request an
    /// `Arc` of the snapshot keeps in-flight work on the set it started with, and retiring
    /// a snapshot drops its companions with it.
    modules: RwLock<Arc<Vec<Module>>>,
    mount_manager: Arc<MountNamespaceManager>,
    zn_companions: Mutex<HashMap<PathBuf, Arc<Mutex<Option<UnixStream>>>>>,
    /// Write ends of cancellation pipes for active `hyos_spawner` SOCK_DGRAM companion
    /// broker threads, keyed by canonical module path. Replacing an entry drops the old
    /// pipe write end, waking the old thread's `poll()` so it exits cleanly.
    zn_brokers: Mutex<HashMap<PathBuf, OwnedFd>>,
    zn_states: Mutex<HashMap<PathBuf, (u32, u32)>>,
    /// Companions spawned and not yet waited for. A companion is a child of a daemon
    /// that never exits, so one that exits stays a zombie until `reap_companions` runs.
    pending_companions: Mutex<Vec<Child>>,
}

impl AppContext {
    /// Takes a reference to the current snapshot. Held only long enough to clone the
    /// `Arc`, so a refresh is never blocked by a slow reader.
    fn modules(&self) -> Arc<Vec<Module>> {
        Arc::clone(&self.modules.read().unwrap())
    }

    fn reap_companions(&self) {
        self.pending_companions
            .lock()
            .unwrap()
            .retain_mut(|child| match child.try_wait() {
                Ok(None) => true,
                Ok(Some(status)) => {
                    if !status.success() {
                        warn!("Companion {} exited: {}", child.id(), status);
                    }
                    false
                }
                Err(e) => {
                    warn!("Cannot wait for companion {}: {}", child.id(), e);
                    false
                }
            });
    }

    /// Rescans the module directory and publishes the result.
    ///
    /// The new snapshot is built completely before anything is published, so a scan that
    /// fails leaves the daemon serving the previous set rather than an empty or partial
    /// one. Returns the number of modules now live.
    fn refresh_modules(&self) -> Result<usize> {
        let modules = load_modules().context("Failed to rescan the module directory")?;
        let count = modules.len();
        let names: Vec<_> = modules.iter().map(|m| m.name.clone()).collect();
        // The status readout is written from what the daemon reports, so a refreshed set
        // has to be reported again or the module list the user sees keeps naming the one
        // the daemon served at startup.
        if let Err(e) = send_startup_info(&modules) {
            warn!("Failed to report the refreshed module list: {:?}", e);
        }
        // The previous snapshot is dropped once the last in-flight reader releases it,
        // which closes its library memfds and its companion sockets. A companion whose
        // socket is closed has no remaining caller, so it exits on its own.
        *self.modules.write().unwrap() = Arc::new(modules);
        request_module_report();
        self.zn_companions.lock().unwrap().clear();
        self.reap_companions();
        info!("Module snapshot refreshed: {} module(s) {:?}", count, names);
        utils::release_free_memory();
        Ok(count)
    }
}

/// Modules suspended for this boot by the crash guard (crash_guard.rs). Read by every module
/// scan, written only by the guard thread.
static SUSPENDED: Mutex<Vec<String>> = Mutex::new(Vec::new());

/// Set while the daemon wants the next injected process to report module results.
static WANT_MODULE_REPORT: AtomicBool = AtomicBool::new(true);
/// `denylist_mode` (settings.rs), re-read whenever config.prop changes.
static DENYLIST_MODE: AtomicU8 = AtomicU8::new(2);
/// The last module results reported, rewritten with the suspended list when that changes.
static MODULE_RESULTS: Mutex<(String, Vec<(String, settings::LoadResult)>)> = Mutex::new((String::new(), Vec::new()));
/// /dev/kmsg when `dmesg_log=1`: key daemon events then survive a crash in pstore.
static KMSG: OnceLock<Option<fs::File>> = OnceLock::new();

/// Mirrors one key event into the kernel log when `dmesg_log=1` (warning level, so the
/// console ramoops keeps it). Never called per app launch.
pub fn kmsg_note(msg: &str) {
    if let Some(Some(f)) = KMSG.get() {
        use std::io::Write;
        let line: String = msg.chars().filter(|c| !c.is_control()).take(400).collect();
        let _ = (&*f).write_all(format!("<4>krizygisk: {}\n", line).as_bytes());
    }
}

fn denylist_mode() -> u8 {
    DENYLIST_MODE.load(Ordering::Relaxed)
}

/// Re-reads denylist_mode; a change drops the cached process flags.
fn reload_denylist_mode() {
    let text = fs::read_to_string(exclude::CONFIG_PATH).unwrap_or_default();
    let mode = settings::parse_denylist_mode(&text).code();
    if DENYLIST_MODE.swap(mode, Ordering::SeqCst) != mode {
        info!("denylist_mode is now {}", mode);
        invalidate_process_flag_cache();
    }
}

fn write_modules_status() {
    let suspended = SUSPENDED.lock().unwrap().clone();
    let results = MODULE_RESULTS.lock().unwrap();
    let text = settings::modules_status_text(&results.0, &results.1, &suspended);
    let dst = config_dir().join("modules.status");
    let tmp = config_dir().join("modules.status.tmp");
    if fs::write(&tmp, text).is_ok() {
        let _ = fs::rename(&tmp, &dst);
    }
}

/// Asks the next injected process for module results (after a start or a refresh).
fn request_module_report() {
    WANT_MODULE_REPORT.store(true, Ordering::SeqCst);
    invalidate_process_flag_cache();
}

fn handle_report_module_loads(stream: &mut UnixStream, context: &AppContext) -> Result<()> {
    let reporter = stream.read_string()?;
    let count = stream.read_usize()?;
    if count > 4096 {
        bail!("ReportModuleLoads: {} entries", count);
    }
    let served: std::collections::HashSet<String> =
        context.modules().iter().map(|m| m.name.clone()).collect();
    let mut results = Vec::new();
    for _ in 0..count {
        let name = stream.read_string()?;
        let code = stream.read_u8()?;
        if let Some(r) = settings::LoadResult::from_code(code) {
            if served.contains(&name) {
                if r != settings::LoadResult::Loaded {
                    warn!("Module `{}` did not load in {}: {}", name, reporter, r.as_str());
                    kmsg_note(&format!("module {} did not load in {}: {}", name, reporter, r.as_str()));
                }
                results.push((name, r));
            }
        }
    }
    *MODULE_RESULTS.lock().unwrap() = (reporter, results);
    write_modules_status();
    if WANT_MODULE_REPORT.swap(false, Ordering::SeqCst) {
        invalidate_process_flag_cache();
    }
    stream.write_u8(1)?;
    Ok(())
}

fn is_suspended(module: &str) -> bool {
    SUSPENDED.lock().unwrap().iter().any(|m| m == module)
}

fn config_dir() -> &'static Path {
    Path::new(exclude::CONFIG_PATH).parent().unwrap_or(Path::new("/"))
}

/// Loads this boot's crash-guard state before the first module scan, so a daemon restarted
/// after a Zygote crash never serves a suspended module again. Returns (enabled, state).
fn init_crash_guard() -> (bool, crash_guard::State) {
    let enabled = crash_guard::parse_enabled(&fs::read_to_string(exclude::CONFIG_PATH).unwrap_or_default());
    let boot_id = crash_guard::read_boot_id();
    let saved = fs::read_to_string(config_dir().join(crash_guard::STATUS_NAME)).unwrap_or_default();
    let state = crash_guard::parse_status(&saved, &boot_id);
    if enabled && !state.suspended.is_empty() {
        warn!("Crash guard: modules suspended for this boot: {:?}", state.suspended);
        *SUSPENDED.lock().unwrap() = state.suspended.clone();
    }
    crash_guard::write_status(config_dir(), enabled, &state);
    (enabled, state)
}

/// Reads new tombstones of this boot when /data/tombstones changes (inotify, no timer) and
/// suspends a module that crashed Zygote or system_server; the module snapshot is then
/// rebuilt without it, so the next Zygote does not load it.
fn spawn_crash_guard(context: Arc<AppContext>, mut state: crash_guard::State) {
    let result = thread::Builder::new()
        .name("zygiskd-crash-guard".into())
        .stack_size(utils::DAEMON_THREAD_STACK)
        .spawn(move || {
        let dir = Path::new(crash_guard::TOMBSTONE_DIR);
        let modules_dir = Path::new(constants::PATH_MODULES_DIR);
        let since = crash_guard::boot_epoch();
        let mut index = crash_guard::BuildIdIndex::default();
        let watch = match crash_guard::watch_dir(crash_guard::TOMBSTONE_DIR) {
            Ok(fd) => Some(fd),
            Err(e) => {
                warn!("Crash guard: cannot watch {}: {}", crash_guard::TOMBSTONE_DIR, e);
                None
            }
        };
        loop {
            let seen_before = state.seen.len();
            let newly = crash_guard::scan(dir, since, &mut state, || crash_guard::module_libraries(modules_dir), &mut index);
            if !newly.is_empty() {
                for m in &newly {
                    warn!("Crash guard: `{}` crashed Zygote or system_server; suspended until reboot", m);
                    kmsg_note(&format!("crash guard suspended module {} until reboot", m));
                }
                *SUSPENDED.lock().unwrap() = state.suspended.clone();
                write_modules_status();
                crash_guard::write_status(config_dir(), true, &state);
                if let Err(e) = context.refresh_modules() {
                    warn!("Crash guard: module refresh failed: {:?}", e);
                }
            } else if state.seen.len() != seen_before {
                crash_guard::write_status(config_dir(), true, &state);
            }
            let Some(fd) = watch.as_ref() else { break };
            if let Err(e) = crash_guard::wait_events(fd) {
                warn!("Crash guard: watch stopped: {}", e);
                break;
            }
        }
    });
    if let Err(e) = result {
        warn!("Crash guard: cannot start: {}", e);
    }
}

// Global paths, initialized once at startup.
static TMP_PATH: OnceLock<String> = OnceLock::new();
static SELF_EXE: OnceLock<PathBuf> = OnceLock::new();
static DAEMON_LOCK: OnceLock<fs::File> = OnceLock::new();
static CONTROLLER_SOCKET: OnceLock<String> = OnceLock::new();
static DAEMON_SOCKET_PATH: OnceLock<String> = OnceLock::new();
static SHARED_MEMORY: OnceLock<SharedShm> = OnceLock::new();

struct SharedShm {
    _rw_fd: OwnedFd,
    ro_fd: OwnedFd,
    layout: *mut constants::ShmLayout,
    len: usize,
    write_lock: Mutex<()>,
}

unsafe impl Send for SharedShm {}
unsafe impl Sync for SharedShm {}

impl SharedShm {
    fn layout(&self) -> &constants::ShmLayout {
        // The mapping outlives this object and every shared field is accessed atomically.
        unsafe { &*self.layout }
    }
}

impl Drop for SharedShm {
    fn drop(&mut self) {
        unsafe {
            libc::munmap(self.layout as *mut _, self.len);
        }
    }
}

/// The main function for the zygiskd daemon.
pub fn main(tmp_path: Option<&str>, self_exe: PathBuf) -> Result<()> {
    info!("Welcome to KriZygisk ({}) !", ZKSU_VERSION);

    initialize_globals(tmp_path, self_exe)?;
    let config_text = fs::read_to_string(exclude::CONFIG_PATH).unwrap_or_default();
    let _ = KMSG.set(if settings::parse_dmesg_log(&config_text) {
        fs::OpenOptions::new().write(true).open("/dev/kmsg").ok()
    } else {
        None
    });
    DENYLIST_MODE.store(settings::parse_denylist_mode(&config_text).code(), Ordering::SeqCst);
    kmsg_note(&format!("daemon {} started, root {:?}, denylist_mode {}", ZKSU_VERSION, root_impl::get(), denylist_mode()));
    let (crash_guard_on, crash_state) = init_crash_guard();
    write_modules_status();
    // Lenient at startup where a refresh is strict: the daemon serves the heartbeat, the
    // process flags and the mount namespaces too, and all of those are worth having even
    // when the module set could not be read. A later `RefreshModules` can still pick it up.
    let modules = load_modules().unwrap_or_else(|e| {
        warn!("Starting with no modules: {:?}", e);
        Vec::new()
    });
    if let Err(e) = send_startup_info(&modules) {
        warn!("Failed to send startup info to controller: {:?}", e);
    }

    let mount_manager = Arc::new(MountNamespaceManager::new());
    let context = Arc::new(AppContext {
        modules: RwLock::new(Arc::new(modules)),
        mount_manager,
        zn_companions: Mutex::new(HashMap::new()),
        zn_brokers: Mutex::new(HashMap::new()),
        zn_states: Mutex::new(HashMap::new()),
        pending_companions: Mutex::new(Vec::new()),
    });
    let listener = create_daemon_socket()?;
    let watcher = spawn_config_watcher();
    if crash_guard_on {
        spawn_crash_guard(Arc::clone(&context), crash_state);
    }

    // Bounded, elastic worker pool (pool.rs): a stalled client can never block accept(),
    // bursts never exhaust thread limits, and an idle daemon keeps one parked worker. When a
    // burst's extra workers leave, the heap they used goes back to the kernel.
    let worker_ctx = Arc::clone(&context);
    let workers = pool::Pool::with_options(
        "zygiskd-worker",
        WORKER_POOL_MIN,
        WORKER_POOL_SIZE,
        WORKER_QUEUE_CAPACITY,
        WORKER_IDLE_TIMEOUT,
        utils::DAEMON_THREAD_STACK,
        Some(utils::release_free_memory),
        move |stream: UnixStream| {
            if let Err(e) = handle_connection(stream, &worker_ctx) {
                warn!("Error handling connection: {:?}", e);
            }
        },
    );

    // Start-up (module scan, memfds, status files) is done: return what it freed.
    utils::release_free_memory();
    info!("Daemon listening on {}", DAEMON_SOCKET_PATH.get().unwrap());

    // Main event loop: accept and dispatch incoming connections to workers.
    for stream in listener.incoming() {
        match stream {
            Ok(stream) => {
                if workers.submit(stream).is_err() {
                    warn!("Worker queue saturated, dropping incoming connection");
                }
            }
            Err(e) => {
                warn!("Failed to accept incoming connection: {}", e);
            }
        }
    }

    // `incoming()` does not end on its own: in practice the daemon leaves by process death,
    // and this is reached only if that ever changes. The watcher is then woken from its
    // blocking poll and joined, bounded.
    if let Some(w) = watcher {
        if !w.stop_and_join(Duration::from_secs(2)) {
            warn!("config watcher did not stop in time");
        }
    }
    Ok(())
}

/// Handles a single incoming connection from Zygisk on a worker thread.
fn handle_connection(mut stream: UnixStream, context: &Arc<AppContext>) -> Result<()> {
    let _ = stream.set_read_timeout(Some(IPC_IO_TIMEOUT));
    let _ = stream.set_write_timeout(Some(IPC_IO_TIMEOUT));

    let action = stream.read_u8()?;
    let action = DaemonSocketAction::try_from(action)
        .with_context(|| format!("Invalid daemon action code: {}", action))?;
    let peer = utils::peer_uid(&stream);
    trace!("New daemon action: {:?} (peer_uid={:?})", action, peer);

    match action {
        DaemonSocketAction::CacheMountNamespace => {
            let pid = stream.read_u32()? as i32;
            // Only the zygote/root context legitimately calls this, for its own pid,
            // before dropping privileges to the forked child's app uid, and a late-injected
            // system_server (uid 1000) for itself. Reject anyone else so an
            // already-specialized app can't poison another pid's cached mount namespace entry.
            if !matches!(peer, Some(0) | Some(AID_SYSTEM)) {
                warn!("CacheMountNamespace: rejecting request from untrusted peer {:?} for pid {}", peer, pid);
            } else {
                context
                    .mount_manager
                    .save_mount_namespace(pid, MountNamespace::Clean)?;
                context
                    .mount_manager
                    .save_mount_namespace(pid, MountNamespace::Root)?;
            }
        }
        DaemonSocketAction::PingHeartbeat => {
            if !matches!(peer, Some(0) | Some(AID_SYSTEM)) {
                warn!("PingHeartbeat: rejecting request from untrusted peer {:?}", peer);
                return Ok(());
            }
            let value = constants::ZYGOTE_INJECTED;
            utils::unix_datagram_sendto(CONTROLLER_SOCKET.get().unwrap(), &value.to_le_bytes())?;
        }
        DaemonSocketAction::ZygoteRestart => {
            if peer != Some(0) {
                warn!("ZygoteRestart: rejecting request from non-root peer {:?}", peer);
                return Ok(());
            }
            info!("Zygote restarted, dropping companions, resetting mount namespaces, and rescanning modules.");
            context.mount_manager.reset();
            // Drop the companions first and unconditionally: they served a framework that
            // no longer exists, and leaving it to the snapshot swap would strand them if
            // the rescan failed.
            for module in context.modules().iter() {
                module.companion.lock().unwrap().take();
            }
            context.zn_companions.lock().unwrap().clear();
            context.zn_states.lock().unwrap().clear();
            write_zn_state_file(&HashMap::new());
            // This is the only refresh a zygote restart gets, so a module installed while
            // the system was up would otherwise wait for a full reboot. A bare stop and
            // start runs no boot script at all, and `ksud soft-reboot` -- which does replay
            // post-fs-data and post-mount -- stops zygote before it does, so post-mount.sh
            // finds no live zygote and sends no rearm.
            //
            // It is also the only safe point to swap the set: a module handle is an index
            // into the list its process read at startup, and a zygote restart takes
            // system_server and every app holding one down with it.
            if let Err(e) = context.refresh_modules() {
                warn!("Serving the previous module snapshot: {:?}", e);
            }
        }
        DaemonSocketAction::SystemServerStarted => {
            if !matches!(peer, Some(0) | Some(AID_SYSTEM)) {
                warn!("SystemServerStarted: rejecting request from untrusted peer {:?}", peer);
                return Ok(());
            }
            let value = constants::SYSTEM_SERVER_STARTED;
            utils::unix_datagram_sendto(CONTROLLER_SOCKET.get().unwrap(), &value.to_le_bytes())?;
        }
        DaemonSocketAction::RefreshModules => {
            if peer != Some(0) {
                warn!("RefreshModules: rejecting request from non-root peer {:?}", peer);
                stream.write_u8(0)?;
                return Ok(());
            }
            let ok = match context.refresh_modules() {
                Ok(_) => 1u8,
                Err(e) => {
                    warn!("Failed to refresh the module snapshot: {:?}", e);
                    0u8
                }
            };
            stream.write_u8(ok)?;
        }
        DaemonSocketAction::GetProcessFlags => handle_get_process_flags(&mut stream)?,
        DaemonSocketAction::UpdateMountNamespace => {
            handle_update_mount_namespace(&mut stream, context)?;
        }
        DaemonSocketAction::ReadModules => {
            if !matches!(peer, Some(0) | Some(AID_SYSTEM)) {
                warn!("ReadModules: rejecting request from untrusted peer {:?}", peer);
                stream.write_usize(0)?;
                return Ok(());
            }
            handle_read_modules(&mut stream, context)?;
        }
        DaemonSocketAction::RequestCompanionSocket => {
            handle_request_companion_socket(&mut stream, context)?;
        }
        DaemonSocketAction::RequestZnCompanionSocket => {
            handle_request_zn_companion_socket(&mut stream, context)?;
        }
        DaemonSocketAction::GetModuleDir => {
            if !matches!(peer, Some(0) | Some(AID_SYSTEM)) {
                warn!("GetModuleDir: rejecting request from untrusted peer {:?}", peer);
                return Ok(());
            }
            handle_get_module_dir(&mut stream, context)?;
        }
        DaemonSocketAction::GetSharedMemoryFd => {
            if peer != Some(0) {
                warn!("GetSharedMemoryFd: rejecting request from non-root peer {:?}", peer);
                stream.write_u8(0)?;
                return Ok(());
            }
            handle_get_shared_memory_fd(&mut stream)?;
        }
        DaemonSocketAction::GetZnPlan => {
            if !matches!(peer, Some(0) | Some(AID_SYSTEM)) {
                warn!("GetZnPlan: rejecting request from untrusted peer {:?}", peer);
                stream.write_usize(0)?;
                return Ok(());
            }
            handle_get_zn_plan(&mut stream, context)?;
        }
        DaemonSocketAction::ReportZnModule => {
            if !matches!(peer, Some(0) | Some(AID_SYSTEM)) {
                warn!("ReportZnModule: rejecting request from untrusted peer {:?}", peer);
                stream.write_u8(0)?;
                return Ok(());
            }
            handle_report_zn_module(&mut stream, context)?;
        }
        DaemonSocketAction::ReportModuleLoads => {
            if !matches!(peer, Some(0) | Some(AID_SYSTEM)) {
                warn!("ReportModuleLoads: rejecting request from untrusted peer {:?}", peer);
                stream.write_u8(0)?;
                return Ok(());
            }
            handle_report_module_loads(&mut stream, context)?;
        }
        DaemonSocketAction::RegisterZnCompanionBroker => {
            if peer != Some(0) {
                warn!(
                    "RegisterZnCompanionBroker: rejecting request from non-root peer {:?}",
                    peer
                );
                stream.write_u8(0)?;
                return Ok(());
            }
            handle_register_zn_companion_broker(&mut stream, context)?;
        }
    }
    Ok(())
}

/// Initializes global path variables from the daemon work directory.
fn initialize_globals(tmp_path: Option<&str>, self_exe: PathBuf) -> Result<()> {
    let tmp_path = match tmp_path {
        // The normal path: the loader passes the work directory via `--workdir`.
        Some(path) if !path.is_empty() => path.to_owned(),
        Some(_) => bail!("TMP_PATH daemon argument is empty"),
        // Escape hatch for manual invocation without `--workdir`.
        None => std::env::var("TMP_PATH").context("TMP_PATH environment variable not set")?,
    };
    let _ = SELF_EXE.set(self_exe);
    TMP_PATH.set(tmp_path).unwrap();

    // Prevent two daemon instances for the same ABI from racing on the control socket.
    let lock_path = format!(
        "{}/{}",
        TMP_PATH.get().unwrap(),
        lp_select!("daemon32.lock", "daemon64.lock")
    );
    let lock_file = fs::OpenOptions::new()
        .create(true)
        .write(true)
        .open(&lock_path)
        .with_context(|| format!("Failed to open daemon lock {}", lock_path))?;
    let ret = unsafe { libc::flock(lock_file.as_raw_fd(), libc::LOCK_EX | libc::LOCK_NB) };
    if ret != 0 {
        bail!(
            "Another zygiskd instance already holds {}: {}",
            lock_path,
            Error::last_os_error()
        );
    }
    let _ = DAEMON_LOCK.set(lock_file);

    CONTROLLER_SOCKET
        .set(format!("{}/init_monitor", TMP_PATH.get().unwrap()))
        .unwrap();
    DAEMON_SOCKET_PATH
        .set(format!(
            "{}/{}",
            TMP_PATH.get().unwrap(),
            lp_select!("/cp32.sock", "/cp64.sock")
        ))
        .unwrap();
    initialize_shared_memory()?;
    Ok(())
}

/// The kernel release (`uname -r`), read with the uname() call instead of running uname.
fn get_kernel_version() -> String {
    let mut u: libc::utsname = unsafe { std::mem::zeroed() };
    if unsafe { libc::uname(&mut u) } != 0 {
        return "Unknown".to_string();
    }
    let raw: Vec<u8> = u.release.iter().take_while(|&&c| c != 0).map(|&c| c as u8).collect();
    String::from_utf8(raw).ok().map(|s| s.trim().to_string()).filter(|s| !s.is_empty())
        .unwrap_or_else(|| "Unknown".to_string())
}

fn get_device_sdk() -> String {
    utils::get_property("ro.build.version.sdk").unwrap_or_else(|_| "Unknown".to_string())
}

fn get_device_abi() -> String {
    let abi = utils::get_property("ro.product.cpu.abi").unwrap_or_else(|_| "Unknown".to_string());
    let arch = std::env::consts::ARCH;
    format!("{} ({})", abi, arch)
}

/// Sends initial status information to the controller.
fn send_startup_info(modules: &[Module]) -> Result<()> {
    let mut msg = Vec::<u8>::new();
    let info = match root_impl::get() {
        root_impl::RootImpl::APatch
        | root_impl::RootImpl::KernelSU
        | root_impl::RootImpl::Magisk => {
            msg.extend_from_slice(&constants::DAEMON_SET_INFO.to_le_bytes());
            
            let mut module_entries = Vec::new();
            for m in modules {
                module_entries.push(settings::module_json(&m.name, "zygisk", "zygote", false));
            }

            // Scan for Zygisk Next modules (zn_modules.txt)
            if let Ok(dir) = fs::read_dir(constants::PATH_MODULES_DIR) {
                for entry in dir.flatten() {
                    let name = entry.file_name().into_string().unwrap_or_default();
                    let zn_file = entry.path().join("zn_modules.txt");
                    let disabled = entry.path().join("disable");
                    let remove = entry.path().join("remove");
                    if zn_file.exists() && !disabled.exists() && !remove.exists() {
                        let mut has_companion = false;
                        let content = fs::read_to_string(&zn_file).unwrap_or_default();
                        for line in content.lines() {
                            let parts: Vec<&str> = line.split_whitespace().collect();
                            if parts.len() >= 2 && parts.iter().any(|&p| p == "companion") {
                                has_companion = true;
                            }
                        }
                        // Native/init targets are never requested a plan; say so instead of
                        // listing them as if they would load (zn_targets.rs).
                        let (target, unsupported) = zn_targets::describe(&content);
                        for t in &unsupported {
                            warn!("ZN module {}: target `{}` is unsupported (KriZygisk injects only Zygote and hyos_spawner)", name, t);
                        }
                        module_entries.push(settings::module_json(&name, "next", &target, has_companion));
                    }
                }
            }

            let modules_json = format!("[{}]", module_entries.join(","));
            format!(
                "root_implementation={:?}\nmodules_count={}\nmodules_list={}\ndevice_kernel={}\ndevice_sdk={}\ndevice_abi={}",
                root_impl::get(),
                module_entries.len(),
                modules_json,
                get_kernel_version(),
                get_device_sdk(),
                get_device_abi()
            )
        }
        _ => {
            msg.extend_from_slice(&constants::DAEMON_SET_ERROR_INFO.to_le_bytes());
            format!("root_implementation=Invalid({:?})", root_impl::get())
        }
    };
    msg.extend_from_slice(&(info.len() as u32 + 1).to_le_bytes());
    msg.extend_from_slice(info.as_bytes());
    msg.push(0); // Null terminator
    utils::unix_datagram_sendto(CONTROLLER_SOCKET.get().unwrap(), &msg)
        .context("Failed to send startup info to controller")
}

/// Detects the device architecture.
fn get_arch() -> Result<&'static str> {
    let system_arch = utils::get_property("ro.product.cpu.abi")?;
    if system_arch.contains("arm") {
        Ok(lp_select!("armeabi-v7a", "arm64-v8a"))
    } else if system_arch.contains("x86") {
        Ok(lp_select!("x86", "x86_64"))
    } else if system_arch.contains("riscv64") {
        Ok("riscv64")
    } else {
        bail!("Unsupported system architecture: {}", system_arch)
    }
}

/// Scans the module directory, loads valid modules, and creates memfds for their libraries.
fn load_modules() -> Result<Vec<Module>> {
    let arch = get_arch()?;
    debug!("Daemon architecture: {arch}");

    let mut modules = Vec::new();
    let dir = match fs::read_dir(constants::PATH_MODULES_DIR) {
        Ok(dir) => dir,
        // No module directory at all means no modules, which is the normal state on a
        // build with no root framework. Anything else is a failure to read a directory
        // that does exist, and must be reported rather than passed off as an empty set:
        // `refresh_modules` would otherwise retire every live module and call it success.
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => {
            warn!("No module directory at {}", constants::PATH_MODULES_DIR);
            return Ok(modules);
        }
        Err(e) => {
            return Err(e)
                .with_context(|| format!("Failed to read {}", constants::PATH_MODULES_DIR));
        }
    };

    for entry in dir.flatten() {
        let name = entry.file_name().into_string().unwrap_or_default();
        let so_path = entry.path().join(format!("zygisk/{arch}.so"));
        let disabled_flag = entry.path().join("disable");
        let remove_flag = entry.path().join("remove");

        if !so_path.exists() || disabled_flag.exists() || remove_flag.exists() {
            continue;
        }
        if is_suspended(&name) {
            warn!("Skipping module `{}`: suspended for this boot by the crash guard", name);
            continue;
        }

        info!("Loading module `{}`...", name);
        match create_library_fd(&so_path, ZYGISK_MODULE_MEMFD_NAME) {
            Ok(lib_fd) => {
                modules.push(Module {
                    name,
                    lib_fd,
                    companion: Mutex::new(None),
                });
            }
            Err(e) => {
                warn!("Failed to create memfd for `{}`: {}", name, e);
            }
        };
    }

    Ok(modules)
}

/// Creates a sealed, read-only memfd containing the module's shared library.
/// This is a security measure to prevent the library from being tampered with after loading.
fn create_library_fd(so_path: &Path, memfd_name: &str) -> Result<OwnedFd> {
    let opts = memfd::MemfdOptions::default().allow_sealing(true);
    let memfd = opts.create(memfd_name)?;

    // Copy the library content into the memfd.
    let file = fs::File::open(so_path)?;
    let mut reader = std::io::BufReader::new(file);
    let mut writer = memfd.as_file();
    std::io::copy(&mut reader, &mut writer)?;

    // Apply seals to make the memfd immutable.
    let mut seals = memfd::SealsHashSet::new();
    seals.insert(memfd::FileSeal::SealShrink);
    seals.insert(memfd::FileSeal::SealGrow);
    seals.insert(memfd::FileSeal::SealWrite);
    seals.insert(memfd::FileSeal::SealSeal);

    if let Err(e) = memfd.add_seals(&seals) {
        // Ignore errors for the sake of compatibility
        warn!("Failed to add seals : {}", e);
    }

    Ok(OwnedFd::from(memfd.into_file()))
}

/// Creates and binds the main daemon Unix socket.
fn create_daemon_socket() -> Result<UnixListener> {
    utils::set_socket_create_context("u:r:zygote:s0")?;
    let listener = utils::unix_listener_from_path(DAEMON_SOCKET_PATH.get().unwrap());
    let _ = utils::set_socket_create_context("");
    listener
}

fn daemon_exe_path() -> PathBuf {
    SELF_EXE
        .get()
        .cloned()
        .or_else(|| std::env::args().next().map(PathBuf::from))
        .unwrap_or_else(|| PathBuf::from("zygiskd"))
}

/// Spawns a companion process for a module: this binary re-executed as
/// `companion <fd>`, holding one end of a socket pair.
fn spawn_companion(context: &AppContext, name: &str, lib_fd: RawFd) -> Result<Option<UnixStream>> {
    let (mut daemon_sock, companion_sock) = UnixStream::pair()?;
    let _ = daemon_sock.set_read_timeout(Some(COMPANION_HANDSHAKE_TIMEOUT));
    let _ = daemon_sock.set_write_timeout(Some(COMPANION_HANDSHAKE_TIMEOUT));

    let self_exe = daemon_exe_path();
    let nice_name = self_exe
        .file_name()
        .and_then(|n| n.to_str())
        .unwrap_or("zygiskd");

    let companion_fd = companion_sock.as_raw_fd();
    let mut command = Command::new(&self_exe);
    command
        .arg0(format!("{}-{}", nice_name, name))
        .arg("companion")
        .arg(companion_fd.to_string());
    // The socket is the one fd that has to survive exec, and clearing the flag is all a
    // child forked from a multi-threaded process should do before it is replaced.
    unsafe {
        command.pre_exec(move || {
            if libc::fcntl(companion_fd, libc::F_SETFD, 0) == -1 {
                return Err(Error::last_os_error());
            }
            Ok(())
        });
    }

    let child = command.spawn().context("Failed to spawn companion")?;
    context.pending_companions.lock().unwrap().push(child);
    // The companion owns its copy now. Keeping ours would deny the read below the EOF it
    // needs when a companion dies before answering.
    drop(companion_sock);

    daemon_sock.write_string(name)?;
    daemon_sock.send_fd(lib_fd)?;

    // Wait for the companion's response to know if it loaded the module successfully.
    match daemon_sock.read_u8()? {
        0 => Ok(None), // Module has no companion entry point or failed to load.
        1 => {
            let _ = daemon_sock.set_read_timeout(None);
            let _ = daemon_sock.set_write_timeout(None);
            Ok(Some(daemon_sock))
        }
        _ => bail!("Invalid response from companion setup"),
    }
}

// --- Action Handlers ---

fn handle_get_process_flags(stream: &mut UnixStream) -> Result<()> {
    let uid = stream.read_u32()? as i32;

    // Legitimate callers ask this while still running as zygote/root, before dropping
    // privileges to `uid`. An already-specialized app connecting directly to this
    // socket would otherwise be able to probe any other uid's root-grant/denylist
    // state, so it gets an empty, uncached answer instead.
    if utils::peer_uid(stream) != Some(0) {
        warn!("GetProcessFlags: rejecting request from non-root peer for uid {}", uid);
        stream.write_u32(0)?;
        return Ok(());
    }

    let mut flags = ProcessFlags::empty();
    let kernel_owns = kernel_hiding::kernel_owns();
    // The exclusion generation this answer is computed from; the cache store below is
    // skipped if a reload published a newer one in the meantime (see cache_guard.rs).
    let mut excl_generation = exclude::generation();

    if root_impl::uid_is_manager(uid) {
        flags |= ProcessFlags::PROCESS_IS_MANAGER;
    } else {
        if root_impl::uid_granted_root(uid) {
            flags |= ProcessFlags::PROCESS_GRANTED_ROOT;
        }
        // denylist_mode 0 ignores the root manager's DenyList entirely.
        if denylist_mode() != 0 && root_impl::uid_should_umount(uid) {
            flags |= ProcessFlags::PROCESS_ON_DENYLIST;
            // The same answer KernelSU's kernel_umount acts on at setuid. KriZygisk's own
            // exclusion list (below) can also ask for unmounting; the kernel does not know it.
            if kernel_owns {
                flags |= ProcessFlags::PROCESS_KERNEL_UNMOUNTS;
            }
            // denylist_mode 1: unmount and load no module, as for an excluded app.
            if denylist_mode() == 1 {
                flags |= ProcessFlags::PROCESS_EXCLUDED;
            }
        }
        if let Ok(app_uid) = u32::try_from(uid) {
            let lk = exclude::lookup(app_uid);
            excl_generation = lk.generation;
            if lk.result.changed() {
                // The lookup itself published a new list (lazy path, or the per-request read
                // while the watcher is down): cached answers of other uids are stale now.
                invalidate_process_flag_cache();
            }
            if lk.result.changed() || matches!(lk.result, exclude::Reconcile::Error(_)) {
                write_watcher_status(false);
            }
            if let Some(unmount) = lk.unmount {
                flags |= ProcessFlags::PROCESS_EXCLUDED;
                if unmount {
                    flags |= ProcessFlags::PROCESS_ON_DENYLIST;
                }
            }
        }
    }

    if WANT_MODULE_REPORT.load(Ordering::SeqCst) {
        flags |= ProcessFlags::PROCESS_WANT_MODULE_REPORT;
    }
    if kernel_owns {
        flags |= ProcessFlags::PROCESS_KERNEL_HIDING;
    }

    match root_impl::get() {
        root_impl::RootImpl::APatch => flags |= ProcessFlags::PROCESS_ROOT_IS_APATCH,
        root_impl::RootImpl::KernelSU => flags |= ProcessFlags::PROCESS_ROOT_IS_KSU,
        root_impl::RootImpl::Magisk => flags |= ProcessFlags::PROCESS_ROOT_IS_MAGISK,
        _ => (), // No flag for None, TooOld, or Multiple
    }

    trace!("Flags for UID {}: {:?}", uid, flags);
    stream.write_u32(flags.bits())?;
    if uid >= 0 {
        cache_process_flags(uid as u32, flags.bits(), excl_generation);
    }
    Ok(())
}

fn handle_update_mount_namespace(stream: &mut UnixStream, context: &AppContext) -> Result<()> {
    let namespace_type = MountNamespace::try_from(stream.read_u8()?)?;

    // Only the zygote/root context, mid-specialize, legitimately needs to setns()
    // into the cached namespaces (setns itself would fail without CAP_SYS_ADMIN for
    // anyone else), but there's no reason to hand the fd out at all to a peer that
    // isn't root.
    if utils::peer_uid(stream) != Some(0) {
        warn!("UpdateMountNamespace: rejecting request from non-root peer");
        stream.write_u8(0)?;
        return Ok(());
    }

    if let Some(fd) = context.mount_manager.get_namespace_fd(namespace_type) {
        // Namespace is already cached, send the FD to the client while keeping Arc<OwnedFd> alive.
        // SUCCESS: Send Status '1', then the FD.
        stream.write_u8(1)?;
        stream.send_fd(fd.as_raw_fd())?;
    } else {
        // FAILURE: Send Status '0'.
        // Do NOT send an FD or random u32 bytes, just stop here.
        warn!("Namespace {:?} is not cached yet.", namespace_type);
        stream.write_u8(0)?;
    }
    Ok(())
}

fn handle_read_modules(stream: &mut UnixStream, context: &AppContext) -> Result<()> {
    // Every injected process comes through here, which is what keeps a companion that
    // died between refreshes from staying a zombie for long.
    context.reap_companions();
    // One snapshot for the whole reply, so the count written first always matches the
    // number of entries that follow even if a refresh lands mid-reply.
    let modules = context.modules();
    stream.write_usize(modules.len())?;
    for module in modules.iter() {
        stream.write_string(&module.name)?;
        stream.send_fd(module.lib_fd.as_raw_fd())?;
    }
    Ok(())
}

/// Resolves a client-supplied module index against a snapshot.
///
/// The index comes from a previous `ReadModules` reply, so a client holding one from a
/// retired snapshot can present an index this one no longer has.
fn module_at(modules: &Arc<Vec<Module>>, index: usize) -> Result<&Module> {
    modules
        .get(index)
        .with_context(|| format!("Module index {} is out of range ({})", index, modules.len()))
}

fn handle_request_companion_socket(stream: &mut UnixStream, context: &AppContext) -> Result<()> {
    let index = stream.read_usize()?;
    let modules = context.modules();
    let module = match module_at(&modules, index) {
        Ok(module) => module,
        Err(e) => {
            warn!("{}", e);
            // Tell the client no companion is available rather than dropping the
            // connection, which is what it already handles.
            stream.write_u8(0)?;
            return Ok(());
        }
    };
    let mut companion = module.companion.lock().unwrap();

    // Check if the existing companion socket is still alive.
    if let Some(sock) = companion.as_ref() {
        if !utils::is_socket_alive(sock) {
            error!(
                "Companion for module `{}` appears to have crashed.",
                module.name
            );
            companion.take();
        }
    }

    // If no companion exists, try to spawn one.
    if companion.is_none() {
        match spawn_companion(context, &module.name, module.lib_fd.as_raw_fd()) {
            Ok(Some(sock)) => {
                trace!("Spawned new companion for `{}`.", module.name);
                *companion = Some(sock);
            }
            Ok(None) => {
                warn!(
                    "Module `{}` does not have a companion entry point.",
                    module.name
                );
            }
            Err(e) => {
                warn!("Failed to spawn companion for `{}`: {}", module.name, e);
            }
        };
    }

    // Send the companion FD to the client if available.
    if let Some(sock) = companion.as_ref() {
        // Clear daemon IPC timeouts before handing the socket off to a long-lived companion.
        let _ = stream.set_read_timeout(None);
        let _ = stream.set_write_timeout(None);
        if let Err(e) = sock.send_fd(stream.as_raw_fd()) {
            error!(
                "Failed to send companion socket FD for module `{}`: {}",
                module.name, e
            );
            // Inform client of failure.
            stream.write_u8(0)?;
        }
        // If successful, the companion itself will notify the client.
    } else {
        // Inform client that no companion is available.
        stream.write_u8(0)?;
    }
    Ok(())
}

/// Verifies that `canonical_lib` is an active ZN module declared with `companion`
/// inside `/data/adb/modules/*/zn_modules.txt`. Prevents arbitrary `.so` loading as root.
fn is_allowed_zn_companion(canonical_lib: &Path) -> bool {
    let Ok(dir) = fs::read_dir(constants::PATH_MODULES_DIR) else {
        return false;
    };
    for entry in dir.flatten() {
        let mod_dir = entry.path();
        if mod_dir.join("disable").exists() || mod_dir.join("remove").exists() {
            continue;
        }
        let zn_file = mod_dir.join("zn_modules.txt");
        let Ok(content) = fs::read_to_string(&zn_file) else {
            continue;
        };
        let Ok(canonical_mod) = fs::canonicalize(&mod_dir) else {
            continue;
        };
        if !canonical_lib.starts_with(&canonical_mod) || canonical_lib == canonical_mod {
            continue;
        }
        for line in content.lines() {
            let tokens: Vec<&str> = line.split_whitespace().collect();
            if tokens.len() < 3 {
                continue;
            }
            if !tokens[1..tokens.len() - 1].contains(&"companion") {
                continue;
            }
            let lib_subpath = tokens.last().unwrap();
            let candidate = if lib_subpath.starts_with('/') {
                PathBuf::from(lib_subpath)
            } else {
                mod_dir.join(lib_subpath)
            };
            if let Ok(resolved) = fs::canonicalize(&candidate) {
                if resolved == canonical_lib {
                    return true;
                }
            }
        }
    }
    false
}

/// Forwards `client_fd` to the ZN companion process for `canonical_lib`, spawning (or
/// respawning) the companion on demand. Returns `true` if the FD was handed to the
/// companion (which is then responsible for writing the 1-byte readiness ack), or `false`
/// if forwarding failed and the caller should fail the client connection.
fn dispatch_zn_companion_fd(context: &AppContext, canonical_lib: &Path, client_fd: RawFd) -> bool {
    // Acquire only a per-module mutex so spawning one ZN companion does not block others.
    let slot = {
        let mut table = context.zn_companions.lock().unwrap();
        Arc::clone(
            table
                .entry(canonical_lib.to_path_buf())
                .or_insert_with(|| Arc::new(Mutex::new(None))),
        )
    };
    let mut companion = slot.lock().unwrap();

    if let Some(sock) = companion.as_ref() {
        if !utils::is_socket_alive(sock) {
            warn!(
                "ZN companion for `{}` appears to have crashed.",
                canonical_lib.display()
            );
            companion.take();
        }
    }

    if companion.is_none() {
        context.reap_companions();
        match spawn_zn_companion(context, canonical_lib) {
            Ok(Some(sock)) => {
                trace!(
                    "Spawned new ZN companion for `{}`.",
                    canonical_lib.display()
                );
                *companion = Some(sock);
            }
            Ok(None) => {
                warn!(
                    "ZN module `{}` does not have a companion entry point.",
                    canonical_lib.display()
                );
            }
            Err(e) => {
                warn!(
                    "Failed to spawn ZN companion for `{}`: {}",
                    canonical_lib.display(),
                    e
                );
            }
        }
    }

    if let Some(sock) = companion.as_ref() {
        match sock.send_fd(client_fd) {
            Ok(()) => return true,
            Err(e) => {
                error!(
                    "Failed to send ZN companion FD for `{}`: {}",
                    canonical_lib.display(),
                    e
                );
                // Drop the broken companion socket so the next request can respawn cleanly.
                companion.take();
            }
        }
    }
    false
}

fn handle_request_zn_companion_socket(stream: &mut UnixStream, context: &AppContext) -> Result<()> {
    let raw_lib_path = stream.read_string()?;
    let canonical_lib = match fs::canonicalize(&raw_lib_path) {
        Ok(p) if is_allowed_zn_companion(&p) => p,
        _ => {
            warn!(
                "RequestZnCompanionSocket: rejecting unregistered ZN companion `{}`",
                raw_lib_path
            );
            stream.write_u8(0)?;
            return Ok(());
        }
    };

    let _ = stream.set_read_timeout(None);
    let _ = stream.set_write_timeout(None);
    if !dispatch_zn_companion_fd(context, &canonical_lib, stream.as_raw_fd()) {
        stream.write_u8(0)?;
    }
    // If dispatch succeeded, the companion itself writes the 1-byte readiness ack.
    Ok(())
}

fn handle_register_zn_companion_broker(
    stream: &mut UnixStream,
    context: &Arc<AppContext>,
) -> Result<()> {
    let raw_lib_path = stream.read_string()?;
    let broker_fd = utils::recv_fd_cloexec(stream.as_raw_fd())
        .context("RegisterZnCompanionBroker: failed to receive broker FD")?;

    let canonical_lib = match fs::canonicalize(&raw_lib_path) {
        Ok(p) if is_allowed_zn_companion(&p) => p,
        _ => {
            warn!(
                "RegisterZnCompanionBroker: rejecting unregistered ZN companion `{}`",
                raw_lib_path
            );
            stream.write_u8(0)?;
            return Ok(());
        }
    };

    let mut sock_type: libc::c_int = 0;
    let mut sock_type_len = size_of::<libc::c_int>() as libc::socklen_t;
    let getsock_ok = unsafe {
        libc::getsockopt(
            broker_fd.as_raw_fd(),
            libc::SOL_SOCKET,
            libc::SO_TYPE,
            &mut sock_type as *mut _ as *mut libc::c_void,
            &mut sock_type_len,
        )
    };
    if getsock_ok != 0 || sock_type != libc::SOCK_DGRAM {
        warn!(
            "RegisterZnCompanionBroker: expected SOCK_DGRAM broker FD for `{}`, got type={}",
            canonical_lib.display(),
            sock_type
        );
        stream.write_u8(0)?;
        return Ok(());
    }

    let mut pipe_fds = [-1 as libc::c_int; 2];
    if unsafe { libc::pipe2(pipe_fds.as_mut_ptr(), libc::O_CLOEXEC) } != 0 {
        let err = Error::last_os_error();
        warn!(
            "RegisterZnCompanionBroker: pipe2 failed for `{}`: {}",
            canonical_lib.display(),
            err
        );
        stream.write_u8(0)?;
        return Ok(());
    }
    let cancel_read = unsafe { std::os::fd::FromRawFd::from_raw_fd(pipe_fds[0]) };
    let cancel_write = unsafe { std::os::fd::FromRawFd::from_raw_fd(pipe_fds[1]) };

    let broker_ctx = Arc::clone(context);
    let broker_lib = canonical_lib.clone();
    match thread::Builder::new()
        .name("zn-broker".to_string())
        .spawn(move || {
            run_zn_companion_broker(broker_fd, cancel_read, broker_lib, broker_ctx);
        }) {
        Ok(_) => {
            // Replacing any previous cancel_write drops its FD, waking any superseded
            // broker thread (e.g. after a hyos_spawner restart) so it exits cleanly.
            context
                .zn_brokers
                .lock()
                .unwrap()
                .insert(canonical_lib.clone(), cancel_write);
            info!(
                "Registered ZN companion broker for `{}`",
                canonical_lib.display()
            );
            stream.write_u8(1)?;
        }
        Err(e) => {
            warn!(
                "Failed to spawn ZN companion broker thread for `{}`: {}",
                canonical_lib.display(),
                e
            );
            stream.write_u8(0)?;
        }
    }
    Ok(())
}

fn run_zn_companion_broker(
    broker_fd: OwnedFd,
    cancel_read: OwnedFd,
    canonical_lib: PathBuf,
    context: Arc<AppContext>,
) {
    let mut pfds = [
        libc::pollfd {
            fd: broker_fd.as_raw_fd(),
            events: libc::POLLIN,
            revents: 0,
        },
        libc::pollfd {
            fd: cancel_read.as_raw_fd(),
            events: libc::POLLIN,
            revents: 0,
        },
    ];

    loop {
        pfds[0].revents = 0;
        pfds[1].revents = 0;
        let ret = unsafe { libc::poll(pfds.as_mut_ptr(), pfds.len() as libc::nfds_t, -1) };
        if ret < 0 {
            let err = Error::last_os_error();
            if err.raw_os_error() == Some(libc::EINTR) {
                continue;
            }
            warn!(
                "ZN companion broker poll failed for `{}`: {}",
                canonical_lib.display(),
                err
            );
            break;
        }

        if pfds[1].revents != 0 {
            debug!(
                "ZN companion broker for `{}` superseded, exiting.",
                canonical_lib.display()
            );
            break;
        }

        if (pfds[0].revents & (libc::POLLERR | libc::POLLNVAL)) != 0 {
            warn!(
                "ZN companion broker socket error for `{}` (revents={:#x})",
                canonical_lib.display(),
                pfds[0].revents
            );
            break;
        }

        if (pfds[0].revents & libc::POLLIN) != 0 {
            match utils::recv_fd_cloexec(broker_fd.as_raw_fd()) {
                Ok(client_fd) => {
                    if !dispatch_zn_companion_fd(&context, &canonical_lib, client_fd.as_raw_fd()) {
                        let fail_ack: u8 = 0;
                        unsafe {
                            libc::send(
                                client_fd.as_raw_fd(),
                                &fail_ack as *const u8 as *const libc::c_void,
                                1,
                                libc::MSG_NOSIGNAL | libc::MSG_DONTWAIT,
                            );
                        }
                    }
                }
                Err(e) => {
                    warn!(
                        "ZN companion broker recv_fd failed for `{}`: {}",
                        canonical_lib.display(),
                        e
                    );
                    if e.raw_os_error() == Some(libc::EBADF) {
                        break;
                    }
                }
            }
        }
    }
}

fn spawn_zn_companion(context: &AppContext, lib_path: &Path) -> Result<Option<UnixStream>> {
    let (mut daemon_sock, companion_sock) = UnixStream::pair()?;
    let _ = daemon_sock.set_read_timeout(Some(COMPANION_HANDSHAKE_TIMEOUT));
    let _ = daemon_sock.set_write_timeout(Some(COMPANION_HANDSHAKE_TIMEOUT));
    let self_exe = daemon_exe_path();

    let companion_fd = companion_sock.as_raw_fd();
    let mut command = Command::new(&self_exe);
    command
        .arg0("zygiskd-zn-companion")
        .arg("zn-companion")
        .arg(lib_path)
        .arg(companion_fd.to_string());
    unsafe {
        command.pre_exec(move || {
            if libc::fcntl(companion_fd, libc::F_SETFD, 0) == -1 {
                return Err(Error::last_os_error());
            }
            Ok(())
        });
    }

    let child = command.spawn().context("Failed to spawn ZN companion")?;
    context.pending_companions.lock().unwrap().push(child);
    drop(companion_sock);

    match daemon_sock.read_u8()? {
        0 => Ok(None),
        1 => {
            let _ = daemon_sock.set_read_timeout(None);
            let _ = daemon_sock.set_write_timeout(None);
            Ok(Some(daemon_sock))
        }
        _ => bail!("Invalid response from ZN companion setup"),
    }
}

fn handle_get_module_dir(stream: &mut UnixStream, context: &AppContext) -> Result<()> {
    let index = stream.read_usize()?;
    let modules = context.modules();
    let module = module_at(&modules, index)?;
    let dir_path = format!("{}/{}", constants::PATH_MODULES_DIR, module.name);
    let dir = fs::File::open(dir_path)?;
    stream.send_fd(dir.as_raw_fd())?;
    Ok(())
}

struct ZnPlanModule {
    lib_path: String,
    companion: bool,
    lib_fd: OwnedFd,
}

fn is_elf_matching_arch(path: &Path) -> bool {
    let mut file = match fs::File::open(path) {
        Ok(f) => f,
        Err(_) => return false,
    };
    use std::io::Read;
    let mut header = [0u8; 5];
    if file.read_exact(&mut header).is_err() {
        return false;
    }
    if &header[..4] != b"\x7FELF" {
        return false;
    }
    let expected_class = if cfg!(target_pointer_width = "64") { 2 } else { 1 };
    header[4] == expected_class
}

fn scan_zn_modules_for_target(process_name: &str, process_path: &str) -> Result<Vec<ZnPlanModule>> {
    let mut results = Vec::new();
    let dir = match fs::read_dir(constants::PATH_MODULES_DIR) {
        Ok(d) => d,
        Err(e) => {
            warn!("Failed to read modules directory for ZN: {}", e);
            return Ok(results);
        }
    };

    let mut seen_libs = std::collections::HashSet::new();

    for entry in dir.flatten() {
        let mod_dir = entry.path();
        let disabled = mod_dir.join("disable");
        let remove = mod_dir.join("remove");
        let zn_file = mod_dir.join("zn_modules.txt");

        if !zn_file.exists() || disabled.exists() || remove.exists() {
            continue;
        }
        if entry.file_name().to_str().is_some_and(is_suspended) {
            continue;
        }

        let content = match fs::read_to_string(&zn_file) {
            Ok(c) => c,
            Err(e) => {
                warn!("Failed to read {}: {}", zn_file.display(), e);
                continue;
            }
        };

        for line in content.lines() {
            let tokens: Vec<&str> = line.split_whitespace().collect();
            if tokens.len() < 2 {
                continue;
            }

            let first = tokens[0];
            let target_matches = if let Some(target_name) = first.strip_prefix("name=") {
                if target_name == "zygote" || target_name == "zygote64" || target_name == "zygote32" {
                    process_name.contains("zygote") || process_name.contains("app_process")
                } else {
                    process_name == target_name
                }
            } else if let Some(target_path) = first.strip_prefix("path=") {
                process_path == target_path
            } else {
                false
            };

            if !target_matches {
                continue;
            }

            let companion = tokens[1..tokens.len() - 1].contains(&"companion");
            let lib_subpath = tokens.last().unwrap();

            let candidate = if lib_subpath.starts_with('/') {
                PathBuf::from(lib_subpath)
            } else {
                mod_dir.join(lib_subpath)
            };

            let canonical_mod = match fs::canonicalize(&mod_dir) {
                Ok(p) => p,
                Err(_) => continue,
            };
            let canonical_lib = match fs::canonicalize(&candidate) {
                Ok(p) => p,
                Err(_) => continue,
            };

            if !canonical_lib.starts_with(&canonical_mod) || canonical_lib == canonical_mod {
                warn!(
                    "ZN module lib `{}` is outside module dir `{}`",
                    canonical_lib.display(),
                    canonical_mod.display()
                );
                continue;
            }

            if !is_elf_matching_arch(&canonical_lib) {
                trace!(
                    "Skipping ZN module lib `{}`: architecture mismatch",
                    canonical_lib.display()
                );
                continue;
            }

            let lib_path_str = canonical_lib.to_string_lossy().into_owned();
            if seen_libs.contains(&lib_path_str) {
                continue;
            }

            match create_library_fd(&canonical_lib, ZN_MODULE_MEMFD_NAME) {
                Ok(lib_fd) => {
                    debug!(
                        "ZN: prepared module `{}` for {} (companion={})",
                        lib_path_str, process_name, companion
                    );
                    seen_libs.insert(lib_path_str.clone());
                    results.push(ZnPlanModule {
                        lib_path: lib_path_str,
                        companion,
                        lib_fd,
                    });
                }
                Err(e) => {
                    warn!("Failed to create memfd for ZN module `{}`: {}", lib_path_str, e);
                }
            }
        }
    }

    Ok(results)
}

fn handle_get_zn_plan(stream: &mut UnixStream, _context: &AppContext) -> Result<()> {
    let process_name = stream.read_string()?;
    let process_path = stream.read_string()?;
    debug!("GetZnPlan request for process: name={}, path={}", process_name, process_path);

    let matching = scan_zn_modules_for_target(&process_name, &process_path)?;
    stream.write_usize(matching.len())?;

    for m in matching {
        stream.write_string(&m.lib_path)?;
        stream.write_u8(if m.companion { 1 } else { 0 })?;
        stream.send_fd(m.lib_fd.as_raw_fd())?;
    }
    Ok(())
}

fn write_zn_state_file(states: &HashMap<PathBuf, (u32, u32)>) {
    let Some(tmp) = TMP_PATH.get() else { return };
    let mut lines: Vec<String> = states
        .iter()
        .map(|(path, (injected, failed))| {
            let state = if *failed > 0 { "failed" } else if *injected > 0 { "injected" } else { "unknown" };
            format!("{} {}", state, path.display())
        })
        .collect();
    // Equal strings are identical, so the unstable sort gives the same file (and is smaller).
    lines.sort_unstable();
    let target = format!("{}/zn_modules_state", tmp);
    let staging = format!("{}.tmp", target);
    let result = fs::write(&staging, lines.join("\n") + "\n").and_then(|_| fs::rename(&staging, &target));
    if let Err(e) = result {
        warn!("Failed to write {}: {}", target, e);
    }
}

fn handle_report_zn_module(stream: &mut UnixStream, context: &AppContext) -> Result<()> {
    let raw_lib_path = stream.read_string()?;
    let injected = stream.read_u8()? != 0;

    // Only canonical paths inside the modules directory are tracked.
    let modules_dir = fs::canonicalize(constants::PATH_MODULES_DIR)?;
    if let Ok(lib_path) = fs::canonicalize(&raw_lib_path) {
        if lib_path.strip_prefix(&modules_dir).is_ok() {
            let mut states = context.zn_states.lock().unwrap();
            let entry = states.entry(lib_path.clone()).or_insert((0, 0));
            if injected {
                entry.0 += 1;
            } else {
                entry.1 += 1;
            }
            debug!(
                "ZN: module `{}` {} (injected={}, failed={})",
                lib_path.display(),
                if injected { "injected" } else { "failed to load" },
                entry.0,
                entry.1
            );
            write_zn_state_file(&states);
        } else {
            warn!("ZN: ignoring report for `{}` outside the modules directory", lib_path.display());
        }
    } else {
        warn!("ZN: ignoring report for unresolvable path `{}`", raw_lib_path);
    }
    stream.write_u8(1)?;
    Ok(())
}

fn handle_get_shared_memory_fd(stream: &mut UnixStream) -> Result<()> {
    if let Some(shm) = SHARED_MEMORY.get() {
        stream.write_u8(1)?;
        stream.send_fd(shm.ro_fd.as_raw_fd())?;
    } else {
        stream.write_u8(0)?;
    }
    Ok(())
}

fn initialize_shared_memory() -> Result<()> {
    let size = size_of::<constants::ShmLayout>();
    let memfd = memfd::MemfdOptions::default()
        .allow_sealing(true)
        .create(SHM_MEMFD_NAME)?;

    {
        let file = memfd.as_file();
        file.set_len(size as u64)?;
    }

    let owned_fd = OwnedFd::from(memfd.into_file());
    let ptr = unsafe {
        libc::mmap(
            std::ptr::null_mut(),
            size,
            libc::PROT_READ | libc::PROT_WRITE,
            libc::MAP_SHARED,
            owned_fd.as_raw_fd(),
            0,
        )
    };
    if ptr == libc::MAP_FAILED {
        bail!(
            "mmap shared memory failed: {}",
            Error::last_os_error()
        );
    }

    // Apply F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_FUTURE_WRITE | F_SEAL_SEAL after our own
    // writable mapping is established, and hand out a read-only fd opened via /proc/self/fd
    // so clients can never map or write to the shared memory memfd even on kernels without
    // F_SEAL_FUTURE_WRITE.
    const F_SEAL_FUTURE_WRITE: libc::c_int = 0x0010;
    let seals_with_future =
        libc::F_SEAL_SHRINK | libc::F_SEAL_GROW | F_SEAL_FUTURE_WRITE | libc::F_SEAL_SEAL;
    if unsafe { libc::fcntl(owned_fd.as_raw_fd(), libc::F_ADD_SEALS, seals_with_future) } != 0 {
        let basic_seals = libc::F_SEAL_SHRINK | libc::F_SEAL_GROW | libc::F_SEAL_SEAL;
        if unsafe { libc::fcntl(owned_fd.as_raw_fd(), libc::F_ADD_SEALS, basic_seals) } != 0 {
            warn!(
                "Failed to add seals to shared memory memfd: {}",
                Error::last_os_error()
            );
        }
    }

    let ro_fd = fs::File::open(format!("/proc/self/fd/{}", owned_fd.as_raw_fd()))
        .map(OwnedFd::from)
        .context("Failed to open read-only handle for shared memory")?;

    let layout = unsafe { &mut *(ptr as *mut constants::ShmLayout) };
    layout.version.store(0, Ordering::Relaxed);
    for entry in layout.entries.iter_mut() {
        entry.uid.store(u32::MAX, Ordering::Relaxed);
        entry.flags.store(0, Ordering::Relaxed);
    }

    SHARED_MEMORY
        .set(SharedShm {
            _rw_fd: owned_fd,
            ro_fd,
            layout: ptr as *mut _,
            len: size,
            write_lock: Mutex::new(()),
        })
        .map_err(|_| {
            unsafe {
                libc::munmap(ptr, size);
            }
            anyhow::anyhow!("Shared memory already initialized")
        })?;

    Ok(())
}

/// Drops every cached entry so the next `GetProcessFlags` of each uid reaches the daemon.
/// Runs after a new exclusion generation is published (see cache_guard.rs).
fn invalidate_process_flag_cache() {
    if let Some(shm) = SHARED_MEMORY.get() {
        cache_guard::invalidate(&shm.write_lock, |_| {
            let layout = shm.layout();
            let base_version = layout.version.load(Ordering::Relaxed);
            layout
                .version
                .store(base_version.wrapping_add(1), Ordering::Relaxed);
            fence(Ordering::Release);

            for entry in layout.entries.iter() {
                entry.uid.store(u32::MAX, Ordering::Relaxed);
                entry.flags.store(0, Ordering::Relaxed);
            }

            layout
                .version
                .store(base_version.wrapping_add(2), Ordering::Release);
        });
    }
}

/// Whether answers may go into the shared cache: only while the config watcher runs, since
/// zygote reads the cache without asking the daemon and nothing else would clear it.
static CACHE_ALLOWED: AtomicBool = AtomicBool::new(false);
static WATCH_STATUS: OnceLock<Arc<WatchStatus>> = OnceLock::new();
static STATUS_WRITE: Mutex<Option<String>> = Mutex::new(None);

/// Writes the watcher status snapshot (`watcher.status` next to `config.prop`) atomically.
/// Counts and fixed codes only. `always` = an event batch or a mode change; otherwise
/// (a lookup) only when the result, the error or the generation differ from the last write.
/// A failure to write is logged and otherwise ignored.
fn write_watcher_status(always: bool) {
    let Some(status) = WATCH_STATUS.get() else {
        return;
    };
    let store = exclude::store();
    let stats = store.stats();
    let generation = store.generation();
    let key = format!(
        "{}/{}/{:?}/{:?}/{}",
        status.mode().code(),
        status.watch_state().code(),
        stats.last_result,
        stats.last_error,
        generation
    );
    let mut last = STATUS_WRITE.lock().unwrap();
    if !always && last.as_deref() == Some(key.as_str()) {
        return;
    }
    let Some(dir) = Path::new(exclude::CONFIG_PATH).parent() else {
        return;
    };
    if !dir.is_dir() {
        return;
    }
    let text = config_watch::render_status(status, &stats, generation);
    let tmp = dir.join("watcher.status.tmp");
    let dst = dir.join("watcher.status");
    let res = fs::write(&tmp, text).and_then(|_| fs::rename(&tmp, &dst));
    match res {
        Ok(()) => *last = Some(key),
        Err(e) => {
            let _ = fs::remove_file(&tmp);
            debug!("watcher status not written: {}", e.kind());
        }
    }
}

/// Starts the event-driven `config.prop` watcher once (config_watch.rs); it also watches
/// `packages.list`, best effort, so app installs and uid changes refresh the exclusion app ids
/// without waiting for a cache miss. The one-second polling thread it replaces is gone; if
/// inotify is unavailable the daemon serves every exclusion lookup with a fresh read and stops
/// using the shared cache instead.
fn spawn_config_watcher() -> Option<config_watch::Watcher> {
    static STARTED: AtomicBool = AtomicBool::new(false);
    if STARTED.swap(true, Ordering::SeqCst) {
        return None;
    }
    let status = Arc::new(WatchStatus::default());
    let _ = WATCH_STATUS.set(Arc::clone(&status));
    let hooks = config_watch::Hooks {
        on_batch: Box::new(|trigger| {
            // Publish first (generation up), then clear the cache: see cache_guard.rs.
            let result = exclude::store().reconcile();
            if result.changed() {
                invalidate_process_flag_cache();
            }
            CACHE_ALLOWED.store(true, Ordering::SeqCst);
            reload_denylist_mode();
            write_watcher_status(true);
            debug!("config.prop/packages.list {:?}: {}", trigger, result.code());
        }),
        on_failure: Box::new(|| {
            CACHE_ALLOWED.store(false, Ordering::SeqCst);
            exclude::store().set_degraded(true);
            invalidate_process_flag_cache();
            write_watcher_status(true);
            warn!("config watcher unavailable: exclusion lookups now read config.prop per request");
        }),
    };
    config_watch::spawn(
        PathBuf::from(exclude::CONFIG_PATH),
        Some(PathBuf::from(exclude::PACKAGES_LIST_PATH)),
        hooks,
        status,
    )
}

fn cache_process_flags(uid: u32, flags: u32, computed_generation: u64) {
    if let Some(shm) = SHARED_MEMORY.get() {
        cache_guard::insert_if_current(
            &shm.write_lock,
            computed_generation,
            exclude::generation,
            || CACHE_ALLOWED.load(Ordering::SeqCst),
            |_| insert_process_flags(shm, uid, flags),
        );
    }
}

fn insert_process_flags(shm: &SharedShm, uid: u32, flags: u32) {
    {
        let layout = shm.layout();
        let base_version = layout.version.load(Ordering::Relaxed);
        layout
            .version
            .store(base_version.wrapping_add(1), Ordering::Relaxed);
        // Publish the odd version before any entry update becomes visible.
        fence(Ordering::Release);

        let mask = constants::SHM_HASH_MAP_SIZE - 1;
        let mut index = (uid as usize) & mask;
        let start_index = index;
        let mut inserted = false;

        loop {
            let entry = &layout.entries[index];
            let current_uid = entry.uid.load(Ordering::Relaxed);
            if current_uid == u32::MAX || current_uid == uid {
                entry.uid.store(uid, Ordering::Relaxed);
                entry.flags.store(flags, Ordering::Relaxed);
                inserted = true;
                break;
            }

            index = (index + 1) & mask;
            if index == start_index {
                break;
            }
        }

        if !inserted {
            warn!("Shared memory cache is full; could not cache uid {}", uid);
        }

        layout
            .version
            .store(base_version.wrapping_add(2), Ordering::Release);
    }
}
