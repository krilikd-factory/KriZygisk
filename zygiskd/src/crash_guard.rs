// src/crash_guard.rs

//! Per-module crash protection for the current boot.
//!
//! When Zygote or system_server crashes inside a module's code, restarting Zygote loads the
//! same module again and the phone loops. The monitor's breaker then turns off injection
//! as a whole. This guard is narrower: it reads the tombstone debuggerd writes for the crash,
//! finds the module whose library holds the crashing frame (by the ELF build id, since the
//! libraries are loaded from memfds and the tombstone shows no module path), and suspends that
//! module alone until the next boot. Every other module keeps working.
//!
//! Attribution is deliberately strict:
//! - only tombstones of this boot, of Zygote (`zygote`, `zygote64`) or of system_server (uid
//!   1000);
//! - the crashing frame `#00` is in the module; or the crash is an abort (SIGABRT) whose
//!   frames are all in libc up to the first one outside it, and that one is in the module;
//! - the build id in the tombstone equals the build id read from the module's library file.
//!
//! The list lives in `crash_protection.status` next to config.prop, tagged with the boot id,
//! so a restarted daemon keeps it and a reboot clears it. `crash_protection=0` turns the
//! guard off. Watching uses inotify on /data/tombstones: no timer, no polling.

use std::collections::{HashMap, HashSet};
use std::fs;
use std::io;
use std::os::fd::{AsRawFd, FromRawFd, OwnedFd};
use std::path::{Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

pub const TOMBSTONE_DIR: &str = "/data/tombstones";
pub const STATUS_NAME: &str = "crash_protection.status";
const MAX_TOMBSTONE_BYTES: u64 = 4 * 1024 * 1024;
const MAX_SEEN: usize = 64;
const MAX_EVENTS: usize = 16;
const MAX_SUSPENDED: usize = 256;
/// Frames read past `#00` while skipping libc for an abort.
const ABORT_FRAME_WINDOW: usize = 8;

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Frame {
    pub index: usize,
    pub path: String,
    pub build_id: Option<String>,
}

#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Tombstone {
    pub pid: i32,
    pub tid: i32,
    pub uid: Option<u32>,
    /// The `>>> name <<<` of the crashing process (its cmdline).
    pub process: String,
    pub signal: Option<i32>,
    /// Backtrace of the crashing thread, in order.
    pub frames: Vec<Frame>,
}

fn after<'a>(line: &'a str, key: &str) -> Option<&'a str> {
    line.find(key).map(|i| &line[i + key.len()..])
}

fn leading_int<T: std::str::FromStr>(s: &str) -> Option<T> {
    let s = s.trim_start();
    let end = s
        .char_indices()
        .find(|&(i, c)| !(c.is_ascii_digit() || (i == 0 && c == '-')))
        .map(|(i, _)| i)
        .unwrap_or(s.len());
    s[..end].parse().ok()
}

fn parse_frame(line: &str) -> Option<Frame> {
    // "      #00 pc 000000000001a2b4  /memfd:jit-cache-zygisk (deleted) (f+20) (BuildId: ab12)"
    let t = line.trim_start();
    let rest = t.strip_prefix('#')?;
    let index: usize = leading_int(rest)?;
    let rest = rest.trim_start_matches(|c: char| c.is_ascii_digit()).trim_start();
    let rest = rest.strip_prefix("pc")?.trim_start();
    let rest = rest.trim_start_matches(|c: char| c.is_ascii_hexdigit()).trim_start();
    let build_id = after(rest, "(BuildId: ").and_then(|b| {
        let id: String = b.chars().take_while(|c| c.is_ascii_hexdigit()).collect();
        (id.len() >= 8 && id.len() <= 128).then(|| id.to_ascii_lowercase())
    });
    let path_end = rest.find(" (").unwrap_or(rest.len());
    Some(Frame { index, path: rest[..path_end].trim().to_owned(), build_id })
}

/// Parses the text form of a tombstone (the `.pb` files are skipped by the caller). Only the
/// header and the first thread's backtrace are read: that is the crashing thread.
pub fn parse_tombstone(text: &str) -> Option<Tombstone> {
    let mut t = Tombstone::default();
    let mut header_seen = false;
    let mut in_backtrace = false;
    for line in text.lines() {
        if !header_seen {
            if let Some(rest) = line.strip_prefix("pid: ") {
                t.pid = leading_int(rest)?;
                t.tid = after(line, "tid: ").and_then(leading_int).unwrap_or(t.pid);
                if let Some(p) = after(line, ">>> ") {
                    t.process = p.split(" <<<").next().unwrap_or("").trim().to_owned();
                }
                header_seen = true;
            }
            continue;
        }
        if t.uid.is_none() {
            if let Some(rest) = line.strip_prefix("uid: ") {
                t.uid = leading_int(rest);
                continue;
            }
        }
        if t.signal.is_none() {
            if let Some(rest) = line.strip_prefix("signal ") {
                t.signal = leading_int(rest);
                continue;
            }
        }
        if line.trim_end() == "backtrace:" {
            if !t.frames.is_empty() {
                break; // a later thread's backtrace
            }
            in_backtrace = true;
            continue;
        }
        if in_backtrace {
            match parse_frame(line) {
                Some(f) => t.frames.push(f),
                None if line.trim().is_empty() && t.frames.is_empty() => {}
                None => break,
            }
        }
    }
    header_seen.then_some(t)
}

fn is_zygote(t: &Tombstone) -> bool {
    matches!(t.process.as_str(), "zygote" | "zygote64")
}

fn is_system_server(t: &Tombstone) -> bool {
    t.process == "system_server" && t.uid == Some(1000)
}

fn is_libc(path: &str) -> bool {
    path.rsplit('/').next() == Some("libc.so")
}

/// The module to suspend for this tombstone, if the crash is attributable to one.
/// `by_build_id` maps a lower-case build id to a module id.
pub fn attribute(t: &Tombstone, by_build_id: &HashMap<String, String>) -> Option<String> {
    if !(is_zygote(t) || is_system_server(t)) {
        return None;
    }
    let lookup = |f: &Frame| f.build_id.as_ref().and_then(|id| by_build_id.get(id)).cloned();
    let first = t.frames.first().filter(|f| f.index == 0)?;
    if let Some(m) = lookup(first) {
        return Some(m);
    }
    if t.signal == Some(6) {
        // abort(): skip libc's own frames, then the next frame must be the module.
        let mut prev = 0;
        for f in t.frames.iter().take(ABORT_FRAME_WINDOW) {
            if f.index != prev {
                return None; // frames out of order: do not guess
            }
            prev += 1;
            if is_libc(&f.path) {
                continue;
            }
            return lookup(f);
        }
    }
    None
}

/// The NT_GNU_BUILD_ID of an ELF file, as lower-case hex, read through PT_NOTE segments.
pub fn elf_build_id(data: &[u8]) -> Option<String> {
    if data.len() < 0x34 || &data[..4] != b"\x7fELF" {
        return None;
    }
    let is64 = match data[4] {
        1 => false,
        2 => true,
        _ => return None,
    };
    if data[5] != 1 {
        return None; // little-endian only (all Android ABIs)
    }
    let u16_at = |o: usize| data.get(o..o + 2).map(|b| u16::from_le_bytes([b[0], b[1]]) as usize);
    let u32_at = |o: usize| {
        data.get(o..o + 4).map(|b| u32::from_le_bytes([b[0], b[1], b[2], b[3]]) as usize)
    };
    let u64_at = |o: usize| {
        data.get(o..o + 8).map(|b| u64::from_le_bytes(b.try_into().unwrap()) as usize)
    };
    let (phoff, phentsize, phnum) = if is64 {
        (u64_at(0x20)?, u16_at(0x36)?, u16_at(0x38)?)
    } else {
        (u32_at(0x1c)?, u16_at(0x2a)?, u16_at(0x2c)?)
    };
    if phnum > 512 || phentsize < if is64 { 56 } else { 32 } {
        return None;
    }
    for i in 0..phnum {
        let ph = phoff.checked_add(i.checked_mul(phentsize)?)?;
        let p_type = u32_at(ph)?;
        if p_type != 4 {
            continue; // PT_NOTE
        }
        let (off, size) = if is64 { (u64_at(ph + 8)?, u64_at(ph + 32)?) } else { (u32_at(ph + 4)?, u32_at(ph + 16)?) };
        let end = off.checked_add(size)?;
        let notes = data.get(off..end)?;
        let mut p = 0;
        while p + 12 <= notes.len() {
            let namesz = u32::from_le_bytes(notes[p..p + 4].try_into().unwrap()) as usize;
            let descsz = u32::from_le_bytes(notes[p + 4..p + 8].try_into().unwrap()) as usize;
            let ntype = u32::from_le_bytes(notes[p + 8..p + 12].try_into().unwrap());
            let name_off = p + 12;
            let desc_off = name_off.checked_add((namesz + 3) & !3)?;
            let next = desc_off.checked_add((descsz + 3) & !3)?;
            if next > notes.len() + 3 {
                break;
            }
            if ntype == 3 && namesz == 4 && notes.get(name_off..name_off + 4) == Some(b"GNU\0") {
                let desc = notes.get(desc_off..desc_off + descsz)?;
                if desc.is_empty() || desc.len() > 64 {
                    return None;
                }
                return Some(desc.iter().map(|b| format!("{:02x}", b)).collect());
            }
            p = next;
        }
    }
    None
}

// ---------------------------------------------------------------------------------------
// State

#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct State {
    pub boot_id: String,
    pub suspended: Vec<String>,
    /// "module|process|signal|tombstone" for the WebUI.
    pub events: Vec<String>,
    /// "name|mtime|size" of tombstones already read this boot.
    pub seen: Vec<String>,
}

fn clean_field(s: &str) -> String {
    s.chars()
        .filter(|c| c.is_ascii_alphanumeric() || "._-+:@".contains(*c))
        .take(128)
        .collect()
}

pub fn status_text(enabled: bool, s: &State) -> String {
    let mut out = format!("schema=1\nenabled={}\nboot_id={}\n", enabled as u8, clean_field(&s.boot_id));
    for m in &s.suspended {
        out += &format!("suspended={}\n", clean_field(m));
    }
    for e in &s.events {
        let parts: Vec<String> = e.split('|').map(clean_field).collect();
        out += &format!("event={}\n", parts.join("|"));
    }
    for k in &s.seen {
        let parts: Vec<String> = k.split('|').map(clean_field).collect();
        out += &format!("seen={}\n", parts.join("|"));
    }
    out
}

/// State saved by an earlier daemon of the same boot; anything else starts empty.
pub fn parse_status(text: &str, boot_id: &str) -> State {
    let mut s = State { boot_id: boot_id.to_owned(), ..State::default() };
    let mut same_boot = false;
    for line in text.lines() {
        if let Some(v) = line.strip_prefix("boot_id=") {
            same_boot = !boot_id.is_empty() && v == clean_field(boot_id);
        }
    }
    if !same_boot {
        return s;
    }
    for line in text.lines() {
        if let Some(v) = line.strip_prefix("suspended=") {
            if !v.is_empty() && s.suspended.len() < MAX_SUSPENDED && !s.suspended.iter().any(|m| m == v) {
                s.suspended.push(v.to_owned());
            }
        } else if let Some(v) = line.strip_prefix("event=") {
            if s.events.len() < MAX_EVENTS {
                s.events.push(v.to_owned());
            }
        } else if let Some(v) = line.strip_prefix("seen=") {
            if s.seen.len() < MAX_SEEN {
                s.seen.push(v.to_owned());
            }
        }
    }
    s
}

impl State {
    pub fn mark_seen(&mut self, key: String) -> bool {
        if self.seen.contains(&key) {
            return false;
        }
        if self.seen.len() >= MAX_SEEN {
            self.seen.remove(0);
        }
        self.seen.push(key);
        true
    }

    pub fn suspend(&mut self, module: &str, event: String) -> bool {
        if self.suspended.iter().any(|m| m == module) || self.suspended.len() >= MAX_SUSPENDED {
            return false;
        }
        self.suspended.push(module.to_owned());
        if self.events.len() >= MAX_EVENTS {
            self.events.remove(0);
        }
        self.events.push(event);
        true
    }
}

pub fn parse_enabled(config: &str) -> bool {
    for line in config.lines() {
        match line.trim_end_matches(['\r', ' ', '\t']) {
            "crash_protection=0" | "crash_protection=off" => return false,
            "crash_protection=1" | "crash_protection=on" => return true,
            _ => {}
        }
    }
    true
}

pub fn write_status(dir: &Path, enabled: bool, s: &State) {
    let tmp = dir.join(format!("{}.tmp", STATUS_NAME));
    let dst = dir.join(STATUS_NAME);
    if fs::write(&tmp, status_text(enabled, s)).is_ok() {
        let _ = fs::rename(&tmp, &dst);
    }
}

pub fn read_boot_id() -> String {
    fs::read_to_string("/proc/sys/kernel/random/boot_id")
        .map(|s| s.trim().to_owned())
        .unwrap_or_default()
}

/// Seconds since the epoch at which this boot started (now minus uptime). Whole seconds
/// only: integer parsing keeps the float parser out of the binary.
pub fn boot_epoch() -> Option<u64> {
    let up = parse_uptime_secs(&fs::read_to_string("/proc/uptime").ok()?)?;
    let now = SystemTime::now().duration_since(UNIX_EPOCH).ok()?.as_secs();
    Some(now.saturating_sub(up))
}

/// The whole seconds of /proc/uptime's first field ("12345.67 ...").
pub fn parse_uptime_secs(text: &str) -> Option<u64> {
    let first = text.split_whitespace().next()?;
    first.split('.').next()?.parse().ok()
}

// ---------------------------------------------------------------------------------------
// Module libraries -> build ids

/// Every library a module can have loaded into Zygote or system_server: its Zygisk
/// libraries (all ABIs) and the ZN libraries listed in zn_modules.txt.
pub fn module_libraries(modules_dir: &Path) -> Vec<(String, PathBuf)> {
    let mut out = Vec::new();
    let Ok(dir) = fs::read_dir(modules_dir) else { return out };
    for entry in dir.flatten() {
        let id = entry.file_name().to_string_lossy().into_owned();
        let mdir = entry.path();
        if let Ok(z) = fs::read_dir(mdir.join("zygisk")) {
            for f in z.flatten() {
                let p = f.path();
                if p.extension().is_some_and(|e| e == "so") {
                    out.push((id.clone(), p));
                }
            }
        }
        if let Ok(text) = fs::read_to_string(mdir.join("zn_modules.txt")) {
            for line in text.lines() {
                if let Some(lib) = line.split_whitespace().last() {
                    if line.split_whitespace().count() >= 2 {
                        let p = if lib.starts_with('/') { PathBuf::from(lib) } else { mdir.join(lib) };
                        out.push((id.clone(), p));
                    }
                }
            }
        }
    }
    out
}

/// Build id -> module id, cached by (path, size, mtime) across calls.
#[derive(Default)]
pub struct BuildIdIndex {
    cache: HashMap<PathBuf, (u64, i64, Option<String>)>,
}

impl BuildIdIndex {
    pub fn map(&mut self, libs: &[(String, PathBuf)]) -> HashMap<String, String> {
        let mut out = HashMap::new();
        let mut live = HashSet::new();
        for (id, path) in libs {
            live.insert(path.clone());
            let Ok(meta) = fs::metadata(path) else { continue };
            use std::os::unix::fs::MetadataExt;
            let key = (meta.size(), meta.mtime());
            let cached = self.cache.get(path).filter(|c| (c.0, c.1) == key).map(|c| c.2.clone());
            let bid = match cached {
                Some(b) => b,
                None => {
                    let b = if meta.size() <= 256 * 1024 * 1024 {
                        fs::read(path).ok().and_then(|d| elf_build_id(&d))
                    } else {
                        None
                    };
                    self.cache.insert(path.clone(), (key.0, key.1, b.clone()));
                    b
                }
            };
            if let Some(b) = bid {
                out.entry(b).or_insert_with(|| id.clone());
            }
        }
        self.cache.retain(|p, _| live.contains(p));
        out
    }
}

// ---------------------------------------------------------------------------------------
// Scanning

/// Text tombstones of this boot not read yet: (name, key).
pub fn pending_tombstones(dir: &Path, since: Option<u64>, state: &State) -> Vec<(PathBuf, String)> {
    let mut out = Vec::new();
    let Ok(rd) = fs::read_dir(dir) else { return out };
    for e in rd.flatten() {
        let name = e.file_name().to_string_lossy().into_owned();
        if !name.starts_with("tombstone_") || name.ends_with(".pb") || name.contains('.') {
            continue;
        }
        let Ok(meta) = e.metadata() else { continue };
        use std::os::unix::fs::MetadataExt;
        if let Some(b) = since {
            if (meta.mtime() as i64) + 5 < b as i64 {
                continue;
            }
        }
        if meta.size() == 0 || meta.size() > MAX_TOMBSTONE_BYTES {
            continue;
        }
        let key = format!("{}|{}|{}", name, meta.mtime(), meta.size());
        if !state.seen.contains(&key) {
            out.push((e.path(), key));
        }
    }
    // Keys start with the file name, unique in one directory: no ties, same order as a stable sort.
    out.sort_unstable_by(|a, b| a.1.cmp(&b.1));
    out
}

/// Reads the pending tombstones, updates `state` and returns the modules newly suspended.
pub fn scan(
    dir: &Path,
    since: Option<u64>,
    state: &mut State,
    libs: impl FnOnce() -> Vec<(String, PathBuf)>,
    index: &mut BuildIdIndex,
) -> Vec<String> {
    let pending = pending_tombstones(dir, since, state);
    if pending.is_empty() {
        return Vec::new();
    }
    let mut parsed = Vec::new();
    for (path, key) in pending {
        state.mark_seen(key);
        let text = match fs::read(&path) {
            Ok(b) => String::from_utf8_lossy(&b).into_owned(),
            Err(_) => continue,
        };
        if let Some(t) = parse_tombstone(&text) {
            if is_zygote(&t) || is_system_server(&t) {
                let name = path.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default();
                parsed.push((name, t));
            }
        }
    }
    if parsed.is_empty() {
        return Vec::new();
    }
    let map = index.map(&libs());
    let mut newly = Vec::new();
    for (name, t) in parsed {
        if let Some(m) = attribute(&t, &map) {
            let event = format!("{}|{}|{}|{}", m, t.process, t.signal.unwrap_or(0), name);
            if state.suspend(&m, event) {
                newly.push(m);
            }
        }
    }
    newly
}

// ---------------------------------------------------------------------------------------
// inotify

/// An inotify descriptor watching `dir` for new or completed files. None if unavailable.
pub fn watch_dir(dir: &str) -> io::Result<OwnedFd> {
    let fd = unsafe { libc::inotify_init1(libc::IN_CLOEXEC) };
    if fd < 0 {
        return Err(io::Error::last_os_error());
    }
    let owned = unsafe { OwnedFd::from_raw_fd(fd) };
    let c = std::ffi::CString::new(dir).map_err(|_| io::Error::from(io::ErrorKind::InvalidInput))?;
    let mask = libc::IN_CREATE | libc::IN_MOVED_TO | libc::IN_CLOSE_WRITE;
    if unsafe { libc::inotify_add_watch(owned.as_raw_fd(), c.as_ptr(), mask) } < 0 {
        return Err(io::Error::last_os_error());
    }
    Ok(owned)
}

/// Blocks until at least one event arrives (no timeout); drains what is queued.
pub fn wait_events(fd: &OwnedFd) -> io::Result<()> {
    let mut buf = [0u8; 4096];
    loop {
        let n = unsafe { libc::read(fd.as_raw_fd(), buf.as_mut_ptr() as *mut _, buf.len()) };
        if n > 0 {
            return Ok(());
        }
        let e = io::Error::last_os_error();
        if n < 0 && e.kind() == io::ErrorKind::Interrupted {
            continue;
        }
        return Err(if n == 0 { io::Error::from(io::ErrorKind::UnexpectedEof) } else { e });
    }
}
