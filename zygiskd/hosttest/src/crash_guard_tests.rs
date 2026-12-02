//! Host tests for crash_guard: tombstone parsing, strict attribution, ELF build ids, state
//! and a full scan over temporary module and tombstone directories.

use crate::crash_guard::{self, BuildIdIndex, State};
use std::collections::HashMap;
use std::fs;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicUsize, Ordering};

static SEQ: AtomicUsize = AtomicUsize::new(0);

struct Dir(PathBuf);
impl Dir {
    fn new() -> Dir {
        let p = std::env::temp_dir().join(format!("kz-cg-{}-{}", std::process::id(), SEQ.fetch_add(1, Ordering::SeqCst)));
        let _ = fs::remove_dir_all(&p);
        fs::create_dir_all(&p).unwrap();
        Dir(p)
    }
}
impl Drop for Dir {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

/// A minimal little-endian ELF with one PT_NOTE holding an NT_GNU_BUILD_ID.
fn elf_with_build_id(is64: bool, id: &[u8]) -> Vec<u8> {
    let mut note = Vec::new();
    note.extend_from_slice(&4u32.to_le_bytes());
    note.extend_from_slice(&(id.len() as u32).to_le_bytes());
    note.extend_from_slice(&3u32.to_le_bytes());
    note.extend_from_slice(b"GNU\0");
    note.extend_from_slice(id);
    while note.len() % 4 != 0 {
        note.push(0);
    }
    let (ehsize, phentsize) = if is64 { (64usize, 56usize) } else { (52, 32) };
    let phoff = ehsize;
    let note_off = phoff + 2 * phentsize;
    let mut d = vec![0u8; note_off];
    d[..4].copy_from_slice(b"\x7fELF");
    d[4] = if is64 { 2 } else { 1 };
    d[5] = 1;
    d[6] = 1;
    let put16 = |d: &mut Vec<u8>, o: usize, v: u16| d[o..o + 2].copy_from_slice(&v.to_le_bytes());
    let put32 = |d: &mut Vec<u8>, o: usize, v: u32| d[o..o + 4].copy_from_slice(&v.to_le_bytes());
    let put64 = |d: &mut Vec<u8>, o: usize, v: u64| d[o..o + 8].copy_from_slice(&v.to_le_bytes());
    if is64 {
        put64(&mut d, 0x20, phoff as u64);
        put16(&mut d, 0x36, phentsize as u16);
        put16(&mut d, 0x38, 2);
        // ph[0]: PT_LOAD (ignored); ph[1]: PT_NOTE
        put32(&mut d, phoff, 1);
        let p = phoff + phentsize;
        put32(&mut d, p, 4);
        put64(&mut d, p + 8, note_off as u64);
        put64(&mut d, p + 32, note.len() as u64);
    } else {
        put32(&mut d, 0x1c, phoff as u32);
        put16(&mut d, 0x2a, phentsize as u16);
        put16(&mut d, 0x2c, 2);
        put32(&mut d, phoff, 1);
        let p = phoff + phentsize;
        put32(&mut d, p, 4);
        put32(&mut d, p + 4, note_off as u32);
        put32(&mut d, p + 16, note.len() as u32);
    }
    d.extend_from_slice(&note);
    d
}

const ID_A: &str = "0123456789abcdef0123456789abcdef01234567";
const ID_B: &str = "fedcba9876543210fedcba9876543210fedcba98";

fn bytes(hex: &str) -> Vec<u8> {
    (0..hex.len()).step_by(2).map(|i| u8::from_str_radix(&hex[i..i + 2], 16).unwrap()).collect()
}

fn tombstone(process: &str, uid: u32, signal: &str, frames: &[&str]) -> String {
    let mut t = String::from(
        "*** *** *** *** *** *** *** *** *** *** *** *** *** *** *** ***\nBuild fingerprint: 'x'\nABI: 'arm64'\n",
    );
    t += &format!("Cmdline: {}\npid: 1234, tid: 1240, name: main  >>> {} <<<\nuid: {}\n", process, process, uid);
    t += &format!("signal {}, code 1 (SEGV_MAPERR), fault addr 0x0\n", signal);
    t += "    x0  0000000000000000\n\nbacktrace:\n";
    for f in frames {
        t += &format!("      {}\n", f);
    }
    t += "\nmemory near x0:\n\n--- --- ---\npid: 1234, tid: 1250, name: other  >>> zygote64 <<<\nbacktrace:\n      #00 pc 0000000000001000  /system/lib64/libc.so (BuildId: 1111111111111111)\n";
    t
}

fn module_frame(i: usize, id: &str) -> String {
    format!("#{:02} pc 000000000001a2b4  /memfd:runtime-ext (deleted) (hook+20) (BuildId: {})", i, id)
}

fn libc_frame(i: usize) -> String {
    format!("#{:02} pc 0000000000058c30  /apex/com.android.runtime/lib64/bionic/libc.so (abort+164) (BuildId: aaaaaaaaaaaaaaaa)", i)
}

fn map() -> HashMap<String, String> {
    HashMap::from([(ID_A.to_owned(), "modA".to_owned()), (ID_B.to_owned(), "modB".to_owned())])
}

#[test]
fn parses_header_and_first_backtrace_only() {
    let f0 = module_frame(0, ID_A);
    let f1 = libc_frame(1);
    let t = crash_guard::parse_tombstone(&tombstone("zygote64", 0, "11 (SIGSEGV)", &[&f0, &f1])).unwrap();
    assert_eq!((t.pid, t.tid, t.uid, t.signal), (1234, 1240, Some(0), Some(11)));
    assert_eq!(t.process, "zygote64");
    assert_eq!(t.frames.len(), 2);
    assert_eq!(t.frames[0].path, "/memfd:runtime-ext");
    assert_eq!(t.frames[0].build_id.as_deref(), Some(ID_A));
    assert_eq!(t.frames[1].index, 1);
    assert!(crash_guard::parse_tombstone("garbage\nno header\n").is_none());
}

#[test]
fn attributes_only_zygote_and_system_server() {
    let f0 = module_frame(0, ID_A);
    let z = crash_guard::parse_tombstone(&tombstone("zygote64", 0, "11 (SIGSEGV)", &[&f0])).unwrap();
    assert_eq!(crash_guard::attribute(&z, &map()).as_deref(), Some("modA"));
    let z32 = crash_guard::parse_tombstone(&tombstone("zygote", 0, "11 (SIGSEGV)", &[&f0])).unwrap();
    assert_eq!(crash_guard::attribute(&z32, &map()).as_deref(), Some("modA"));
    let ss = crash_guard::parse_tombstone(&tombstone("system_server", 1000, "11 (SIGSEGV)", &[&f0])).unwrap();
    assert_eq!(crash_guard::attribute(&ss, &map()).as_deref(), Some("modA"));
    // Same name with another uid, ordinary apps, app zygotes: never.
    for (p, uid) in [("system_server", 10123), ("com.example.app", 10123), ("com.android.chrome_zygote", 99000), ("webview_zygote", 1053)] {
        let t = crash_guard::parse_tombstone(&tombstone(p, uid, "11 (SIGSEGV)", &[&f0])).unwrap();
        assert_eq!(crash_guard::attribute(&t, &map()), None, "{}", p);
    }
}

#[test]
fn frame_zero_must_be_the_module_unless_abort_through_libc() {
    let m1 = module_frame(1, ID_B);
    let l0 = libc_frame(0);
    // SIGSEGV in libc called from the module: not attributed.
    let t = crash_guard::parse_tombstone(&tombstone("zygote64", 0, "11 (SIGSEGV)", &[&l0, &m1])).unwrap();
    assert_eq!(crash_guard::attribute(&t, &map()), None);
    // abort() in libc called from the module: attributed.
    let l1 = libc_frame(1);
    let m2 = module_frame(2, ID_B);
    let t = crash_guard::parse_tombstone(&tombstone("zygote64", 0, "6 (SIGABRT)", &[&l0, &l1, &m2])).unwrap();
    assert_eq!(crash_guard::attribute(&t, &map()).as_deref(), Some("modB"));
    // abort() whose first non-libc frame is some other library: not attributed.
    let other = "#01 pc 0000000000001234  /system/lib64/libart.so (BuildId: 2222222222222222)";
    let t = crash_guard::parse_tombstone(&tombstone("zygote64", 0, "6 (SIGABRT)", &[&l0, other, &m2])).unwrap();
    assert_eq!(crash_guard::attribute(&t, &map()), None);
    // Unknown build id, missing build id: not attributed.
    let unknown = module_frame(0, "9999999999999999");
    let t = crash_guard::parse_tombstone(&tombstone("zygote64", 0, "11 (SIGSEGV)", &[&unknown])).unwrap();
    assert_eq!(crash_guard::attribute(&t, &map()), None);
    let noid = "#00 pc 0000000000001234  <anonymous:7a0000>";
    let t = crash_guard::parse_tombstone(&tombstone("zygote64", 0, "11 (SIGSEGV)", &[noid])).unwrap();
    assert_eq!(crash_guard::attribute(&t, &map()), None);
}

#[test]
fn build_id_from_elf32_and_elf64() {
    assert_eq!(crash_guard::elf_build_id(&elf_with_build_id(true, &bytes(ID_A))).as_deref(), Some(ID_A));
    assert_eq!(crash_guard::elf_build_id(&elf_with_build_id(false, &bytes(ID_B))).as_deref(), Some(ID_B));
    assert_eq!(crash_guard::elf_build_id(b"not an elf at all, just text........................."), None);
    let mut truncated = elf_with_build_id(true, &bytes(ID_A));
    truncated.truncate(truncated.len() - 10);
    assert_eq!(crash_guard::elf_build_id(&truncated), None);
}

#[test]
fn build_id_matches_readelf_on_a_real_binary() {
    let exe = std::env::current_exe().unwrap();
    let ours = crash_guard::elf_build_id(&fs::read(&exe).unwrap());
    let out = std::process::Command::new("readelf").arg("-n").arg(&exe).output();
    if let Ok(out) = out {
        let text = String::from_utf8_lossy(&out.stdout);
        if let Some(line) = text.lines().find(|l| l.contains("Build ID:")) {
            let want = line.split("Build ID:").nth(1).unwrap().trim().to_owned();
            assert_eq!(ours.as_deref(), Some(want.as_str()));
            return;
        }
    }
    eprintln!("readelf unavailable or no build id; skipped the cross-check");
}

#[test]
fn state_is_per_boot_and_bounded() {
    let mut s = State { boot_id: "boot-1".into(), ..State::default() };
    assert!(s.suspend("modA", "modA|zygote64|11|tombstone_00".into()));
    assert!(!s.suspend("modA", "again".into()));
    assert!(s.mark_seen("tombstone_00|1|2".into()));
    assert!(!s.mark_seen("tombstone_00|1|2".into()));
    let text = crash_guard::status_text(true, &s);
    assert!(text.starts_with("schema=1\nenabled=1\nboot_id=boot-1\n"));
    assert!(text.contains("suspended=modA\n"));
    let same = crash_guard::parse_status(&text, "boot-1");
    assert_eq!(same.suspended, vec!["modA".to_string()]);
    assert_eq!(same.seen, vec!["tombstone_00|1|2".to_string()]);
    let next_boot = crash_guard::parse_status(&text, "boot-2");
    assert!(next_boot.suspended.is_empty() && next_boot.seen.is_empty());
    assert!(crash_guard::parse_status(&text, "").suspended.is_empty());
    for i in 0..100 {
        s.mark_seen(format!("t{}|0|1", i));
    }
    assert_eq!(s.seen.len(), 64);
    // Fields are sanitized: no newlines or separators smuggled into the status file.
    let mut evil = State { boot_id: "b\nsuspended=x".into(), ..State::default() };
    evil.suspend("m\nsuspended=y", "a|b\nc|d|e".into());
    let t = crash_guard::status_text(false, &evil);
    assert_eq!(t.lines().filter(|l| l.starts_with("suspended=")).count(), 1);
    assert!(!t.contains("suspended=y\n") && !t.contains("suspended=x\n"));
}

#[test]
fn enabled_by_default() {
    assert!(crash_guard::parse_enabled(""));
    assert!(crash_guard::parse_enabled("anonymous_memory=1\n"));
    assert!(!crash_guard::parse_enabled("crash_protection=0\n"));
    assert!(!crash_guard::parse_enabled("x=1\ncrash_protection=off\r\n"));
    assert!(crash_guard::parse_enabled("crash_protection=1\n"));
}

fn write_module(root: &Path, id: &str, file: &str, elf: &[u8]) {
    let d = root.join(id).join("zygisk");
    fs::create_dir_all(&d).unwrap();
    fs::write(d.join(file), elf).unwrap();
}

#[test]
fn scan_suspends_once_and_remembers_seen() {
    let modules = Dir::new();
    let tombs = Dir::new();
    write_module(&modules.0, "modA", "arm64-v8a.so", &elf_with_build_id(true, &bytes(ID_A)));
    write_module(&modules.0, "modB", "armeabi-v7a.so", &elf_with_build_id(false, &bytes(ID_B)));
    // A ZN module listed in zn_modules.txt.
    let zn_dir = modules.0.join("znmod");
    fs::create_dir_all(zn_dir.join("lib")).unwrap();
    fs::write(zn_dir.join("lib/libzn.so"), elf_with_build_id(true, &bytes("abababababababababababababababab"))).unwrap();
    fs::write(zn_dir.join("zn_modules.txt"), "name=zygote64 lib/libzn.so\n").unwrap();

    let fa = module_frame(0, ID_A);
    fs::write(tombs.0.join("tombstone_00"), tombstone("zygote64", 0, "11 (SIGSEGV)", &[&fa])).unwrap();
    fs::write(tombs.0.join("tombstone_00.pb"), b"\x08\x01binary").unwrap();
    let fapp = module_frame(0, ID_B);
    fs::write(tombs.0.join("tombstone_01"), tombstone("com.example", 10100, "11 (SIGSEGV)", &[&fapp])).unwrap();
    let fzn = module_frame(0, "abababababababababababababababab");
    fs::write(tombs.0.join("tombstone_02"), tombstone("system_server", 1000, "11 (SIGSEGV)", &[&fzn])).unwrap();

    let mut state = State { boot_id: "b".into(), ..State::default() };
    let mut index = BuildIdIndex::default();
    let libs = || crash_guard::module_libraries(&modules.0);
    let newly = crash_guard::scan(&tombs.0, None, &mut state, libs, &mut index);
    let mut sorted = newly.clone();
    sorted.sort();
    assert_eq!(sorted, vec!["modA".to_string(), "znmod".to_string()]);
    assert_eq!(state.seen.len(), 3, "text tombstones only: {:?}", state.seen);
    assert_eq!(state.events.len(), 2);
    // Second scan: nothing new, nothing re-read.
    let again = crash_guard::scan(&tombs.0, None, &mut state, || panic!("libraries must not be rescanned"), &mut index);
    assert!(again.is_empty());
    // A tombstone rewritten in place (same slot, new content) is read again.
    let fb = module_frame(0, ID_B);
    fs::write(tombs.0.join("tombstone_01"), tombstone("zygote", 0, "11 (SIGSEGV)", &[&fb, &fb, &fb])).unwrap();
    let third = crash_guard::scan(&tombs.0, None, &mut state, || crash_guard::module_libraries(&modules.0), &mut index);
    assert_eq!(third, vec!["modB".to_string()]);
}

#[test]
fn old_tombstones_are_ignored() {
    let modules = Dir::new();
    let tombs = Dir::new();
    write_module(&modules.0, "modA", "arm64-v8a.so", &elf_with_build_id(true, &bytes(ID_A)));
    let fa = module_frame(0, ID_A);
    fs::write(tombs.0.join("tombstone_05"), tombstone("zygote64", 0, "11 (SIGSEGV)", &[&fa])).unwrap();
    let mut state = State::default();
    let future = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).unwrap().as_secs() + 3600;
    let newly = crash_guard::scan(&tombs.0, Some(future), &mut state, || crash_guard::module_libraries(&modules.0), &mut BuildIdIndex::default());
    assert!(newly.is_empty() && state.seen.is_empty());
}

#[test]
fn inotify_wakes_on_new_file() {
    let d = Dir::new();
    let fd = crash_guard::watch_dir(d.0.to_str().unwrap()).unwrap();
    let p = d.0.join("tombstone_07");
    let h = std::thread::spawn(move || {
        std::thread::sleep(std::time::Duration::from_millis(100));
        fs::write(p, b"x").unwrap();
    });
    crash_guard::wait_events(&fd).unwrap();
    h.join().unwrap();
}

#[test]
fn uptime_whole_seconds() {
    assert_eq!(crash_guard::parse_uptime_secs("12345.67 54321.00\n"), Some(12345));
    assert_eq!(crash_guard::parse_uptime_secs("7 1"), Some(7));
    assert_eq!(crash_guard::parse_uptime_secs(""), None);
    assert_eq!(crash_guard::parse_uptime_secs("x.5 1"), None);
}
