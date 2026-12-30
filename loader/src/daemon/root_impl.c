// root_impl/{mod,apatch,kernelsu,magisk}.rs: which root solution is active, detected once at
// startup, and its answers about uids (root grant, DenyList/umount list, manager). Magisk's
// are in magisk.c.
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "zd.h"

static int g_root = ROOT_NONE;

const char *zd_root_name(int r) {
    return zd_nth("None\0TooOld\0Multiple\0APatch\0KernelSU\0Magisk", r >= 0 && r <= ROOT_MAGISK ? r : 0);
}

int zd_root_get(void) { return g_root; }

// Managers are known by their user-0 uid (kernel answer, user_de/0 owner); the same app in
// another user (uid + N*100000) is the manager too (NyaZygisk 17486b4).
static bool same_app_id(int32_t uid, uint32_t manager) {
    return uid >= 0 && manager != UINT32_MAX && (uint32_t) uid % 100000u == manager % 100000u;
}

static bool uid_owns(const char *path, int32_t uid) {
    struct stat st;
    return stat(path, &st) == 0 && same_app_id(uid, st.st_uid);
}

// ---------------------------------------------------------------------------------------------
// APatch

#define V_NONE ZD_V_NONE
#define V_SUPPORTED ZD_V_SUPPORTED
#define V_TOO_OLD ZD_V_TOO_OLD

// "apd -V" answers "apd <version>".
static int apd_version(const char *prog) {
    char *argv[] = {(char *) prog, "-V", NULL};
    size_t n;
    char *out = zd_run_capture(prog, argv, STDIO_INHERIT, &n);
    if (out == NULL) return V_NONE;
    const char *cur = out, *tok;
    size_t tl;
    int r = V_NONE;
    int64_t v;
    if (next_token(&cur, out + n, &tok, &tl) && next_token(&cur, out + n, &tok, &tl) &&
        parse_int(tok, tl, INT32_MIN, INT32_MAX, &v))
        r = v >= MIN_APATCH_VERSION ? V_SUPPORTED : V_TOO_OLD;
    free(out);
    return r;
}

// The apd on PATH first. The fixed /data/adb/apd is asked only when APatch itself started this
// chain (it exports APATCH to its scripts, and the monitor and this daemon inherit it): a
// PATH without apd's directory then still finds it, while a binary left there by an earlier
// install never counts as a second root solution next to KernelSU or Magisk.
static int apatch_detect(void) {
    int r = apd_version("apd");
    const char *env = getenv("APATCH");
    if (r == V_NONE && env != NULL && env[0] != '\0') r = apd_version(ZD_APD_BIN);
    return r;
}

// /data/adb/ap/package_config: a header row, then "pkg,exclude,allow,uid,...". Any unreadable
// or non-UTF-8 content fails the whole read (as BufRead::read_line did).
static bool apatch_query(int32_t uid, bool want_allow) {
    size_t n;
    char *text = read_text(ZD_APATCH_CONFIG, &n);
    if (text == NULL) {
        LOGD("Could not check APatch %s status", want_allow ? "root grant" : "denylist");
        return false;
    }
    const char *cur = text, *end = text + n, *l;
    size_t len;
    bool header = true, hit = false;
    while (next_line(&cur, end, &l, &len)) {
        if (header) {
            header = false;
            continue;
        }
        trim(&l, &len);
        const char *f[6];
        size_t fl[6], nf = 0;
        const char *p = l, *e = l + len;
        while (p <= e && nf < 6) {
            const char *c = memchr(p, ',', (size_t) (e - p));
            f[nf] = p;
            fl[nf] = c ? (size_t) (c - p) : (size_t) (e - p);
            nf++;
            p = c ? c + 1 : e + 1;
        }
        int64_t exclude, allow, u;
        if (nf < 6 || !parse_int(f[1], fl[1], 0, UINT8_MAX, &exclude) ||
            !parse_int(f[2], fl[2], 0, UINT8_MAX, &allow) ||
            !parse_int(f[3], fl[3], INT32_MIN, INT32_MAX, &u))
            continue;
        if (u == uid && (want_allow ? allow == 1 : exclude == 1)) hit = true;
    }
    free(text);
    return hit;
}

// ---------------------------------------------------------------------------------------------
// KernelSU: the ioctl interface first, the legacy prctl one as the fallback.

#define KSU_INSTALL_MAGIC1 0xDEADBEEFu
#define KSU_INSTALL_MAGIC2 0xCAFEBABEu
#define KSU_IOCTL_GET_INFO 0x80004B02u
#define KSU_IOCTL_GET_INFO_16 0x80104B02u
#define KSU_IOCTL_UID_GRANTED_ROOT 0xC0004B08u
#define KSU_IOCTL_UID_SHOULD_UMOUNT 0xC0004B09u
#define KSU_IOCTL_GET_MANAGER_UID 0x80004B0Au
#define KSU_IOCTL_GET_FEATURE 0xC0004B0Du
#define KSU_IOCTL_SET_FEATURE 0x40004B0Eu
#define KSU_FEATURE_KERNEL_UMOUNT 1u
#define KSU_FEATURE_FLAG_SUPPORTED 1u
#define KSU_FEATURE_FLAG_FORCED 2u
#define KERNEL_SU_OPTION ((int) 0xdeadbeefu)
#define CMD_GET_VERSION 2
#define CMD_UID_GRANTED_ROOT 12
#define CMD_UID_SHOULD_UMOUNT 13
#define CMD_GET_MANAGER_UID 16
#define CMD_HOOK_MODE 0xC0DEAD1Aul

static int ksu_version = V_NONE;
static int ksu_fd = -1; // ioctl method when >= 0, else prctl
static bool ksu_next, ksu_manager_uid;

static int scan_driver_fd(void) {
    DIR *d = opendir("/proc/self/fd");
    if (d == NULL) return -1;
    int found = -1;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && found < 0) {
        char p[64], l[256];
        snprintf(p, sizeof(p), "/proc/self/fd/%s", e->d_name);
        ssize_t r = readlink(p, l, sizeof(l) - 1);
        if (r <= 0) continue;
        l[r] = '\0';
        int64_t v;
        if (strstr(l, "[ksu_driver]") && parse_int(e->d_name, strlen(e->d_name), INT32_MIN, INT32_MAX, &v))
            found = (int) v;
    }
    closedir(d);
    return found;
}

// *owned says whether the fd came from the reboot knock, so a failed probe closes only its own.
// Both paths get FD_CLOEXEC: companions and anything else zygiskd execs must not inherit a
// [ksu_driver] fd, which shows in their /proc/<pid>/fd (NyaZygisk 17486b4).
static int init_driver_fd(bool *owned) {
    int fd = scan_driver_fd();
    *owned = fd < 0;
    if (fd < 0) syscall(SYS_reboot, KSU_INSTALL_MAGIC1, KSU_INSTALL_MAGIC2, 0, &fd);
    if (fd < 0) return -1;
    fcntl(fd, F_SETFD, fcntl(fd, F_GETFD) | FD_CLOEXEC);
    return fd;
}

static bool ksu_ioctl(unsigned req, void *arg) { return ioctl(ksu_fd, (int) req, arg) >= 0; }

static int ksu_classify(int32_t v) {
    if (MIN_KSU_VERSION <= v && path_exists("/data/adb/ksud")) {
        if (v > MAX_KSU_VERSION) LOGI("KernelSU fork with its own version scale (%d): supported", v);
        return V_SUPPORTED;
    }
    if (v < MIN_KSU_VERSION) return V_TOO_OLD;
    return V_NONE; // too new without ksud: try the next method
}

static int ksu_detect(void) {
    bool owned;
    int fd = init_driver_fd(&owned);
    if (fd >= 0) {
        // Variant kernels (SukiSU) encode the 16-byte struct's size in GET_INFO; upstream
        // supercalls.h uses size 0. Try the sized one first (NyaZygisk 17486b4).
        struct {
            uint32_t version, flags, features, uapi;
        } cmd = {0, 0, 0, 0};
        ksu_fd = fd;
        if ((ksu_ioctl(KSU_IOCTL_GET_INFO_16, &cmd) && (int32_t) cmd.version > 0) ||
            (ksu_ioctl(KSU_IOCTL_GET_INFO, &cmd) && (int32_t) cmd.version > 0)) {
            int r = ksu_classify((int32_t) cmd.version);
            if (r != V_NONE) return r;
        }
        ksu_fd = -1;
        if (owned) close(fd);
    }
    int32_t version = 0;
    prctl(KERNEL_SU_OPTION, CMD_GET_VERSION, &version, 0, 0);
    if (version > 0) {
        char mode[16] = {0};
        prctl(KERNEL_SU_OPTION, CMD_HOOK_MODE, mode, 0, 0);
        ksu_next = mode[0] != 0;
        uint32_t ok = 0;
        prctl(KERNEL_SU_OPTION, CMD_GET_MANAGER_UID, 0, 0, &ok);
        ksu_manager_uid = ok == (uint32_t) KERNEL_SU_OPTION;
        return ksu_classify(version);
    }
    return V_NONE;
}

// Legacy boolean query: the kernel confirms by writing the magic number back.
static bool ksu_prctl_bool(int cmd, int32_t uid) {
    uint32_t payload = 0, ok = 0;
    prctl(KERNEL_SU_OPTION, cmd, uid, &payload, &ok);
    return ok == (uint32_t) KERNEL_SU_OPTION && *(uint8_t *) &payload != 0;
}

static bool ksu_granted_root(int32_t uid) {
    if (ksu_version == V_NONE) return false;
    if (ksu_fd >= 0) {
        struct {
            uint32_t uid;
            uint8_t granted;
        } c = {(uint32_t) uid, 0};
        return ksu_ioctl(KSU_IOCTL_UID_GRANTED_ROOT, &c) && c.granted != 0;
    }
    return ksu_prctl_bool(CMD_UID_GRANTED_ROOT, uid);
}

static bool ksu_should_umount(int32_t uid) {
    if (ksu_version == V_NONE) return false;
    if (ksu_fd >= 0) {
        struct {
            uint32_t uid;
            uint8_t should_umount;
        } c = {(uint32_t) uid, 0};
        return ksu_ioctl(KSU_IOCTL_UID_SHOULD_UMOUNT, &c) && c.should_umount != 0;
    }
    return ksu_prctl_bool(CMD_UID_SHOULD_UMOUNT, uid);
}

static bool ksu_is_manager(int32_t uid) {
    if (ksu_version == V_NONE) return false;
    if (ksu_fd >= 0) {
        struct {
            uint32_t uid;
        } c = {0};
        return ksu_ioctl(KSU_IOCTL_GET_MANAGER_UID, &c) && same_app_id(uid, c.uid);
    }
    if (ksu_manager_uid) {
        uint32_t manager = 0, ok = 0;
        prctl(KERNEL_SU_OPTION, CMD_GET_MANAGER_UID, &manager, 0, &ok);
        if (ok == (uint32_t) KERNEL_SU_OPTION) return same_app_id(uid, manager);
    }
    return uid_owns(ksu_next ? "/data/user_de/0/com.rifsxd.ksunext" : "/data/user_de/0/me.weishu.kernelsu", uid);
}

static void ksu_set_kernel_umount(bool on) {
    if (ksu_version == V_NONE || ksu_fd < 0) return;
    // Read first (upstream f719d85): nothing to write when the kernel lacks the feature, a boot
    // parameter forces it (SET is refused then) or it already has the wanted value. Kernels
    // without GET_FEATURE fail the read and are written as before.
    struct {
        uint32_t feature_id;
        uint64_t value;
        uint8_t supported;
    } g = {KSU_FEATURE_KERNEL_UMOUNT, 0, 0};
    if (ksu_ioctl(KSU_IOCTL_GET_FEATURE, &g) &&
        (!(g.supported & KSU_FEATURE_FLAG_SUPPORTED) || (g.supported & KSU_FEATURE_FLAG_FORCED) ||
         (g.value != 0) == on))
        return;
    struct {
        uint32_t feature_id;
        uint64_t value;
    } c = {KSU_FEATURE_KERNEL_UMOUNT, on ? 1u : 0u};
    if (!ksu_ioctl(KSU_IOCTL_SET_FEATURE, &c))
        LOGW("Failed to set KernelSU kernel_umount=%s: %s", on ? "true" : "false", strerror(errno));
    else if (on) LOGI("KernelSU kernel_umount enabled; the kernel owns per-app unmounting");
    else LOGI("KernelSU kernel_umount disabled; KriZygisk owns mount cleanup");
}

// ---------------------------------------------------------------------------------------------
// Dispatch

void zd_root_setup(void) {
    int ap = apatch_detect();
    ksu_version = ksu_detect();
    int mg = zd_mg_detect();
    int count = (ap != V_NONE) + (ksu_version != V_NONE) + (mg != V_NONE);
    if (count > 1) {
        g_root = ROOT_MULTIPLE;
        LOGW("More than one root solution answered:%s%s%s", ap != V_NONE ? " APatch" : "",
             ksu_version != V_NONE ? " KernelSU" : "", mg != V_NONE ? " Magisk" : "");
    }
    else if (ap != V_NONE) g_root = ap == V_SUPPORTED ? ROOT_APATCH : ROOT_TOO_OLD;
    else if (ksu_version != V_NONE) g_root = ksu_version == V_SUPPORTED ? ROOT_KERNELSU : ROOT_TOO_OLD;
    else if (mg != V_NONE) g_root = mg == V_SUPPORTED ? ROOT_MAGISK : ROOT_TOO_OLD;
    else g_root = ROOT_NONE;
}

bool zd_root_uid_granted_root(int32_t uid) {
    switch (g_root) {
        case ROOT_APATCH: return apatch_query(uid, true);
        case ROOT_KERNELSU: return ksu_granted_root(uid);
        case ROOT_MAGISK: return zd_mg_query(ZD_MG_GRANTED, uid);
        default: return false;
    }
}

bool zd_root_uid_grant_is_timed(int32_t uid) {
    return g_root == ROOT_MAGISK && zd_mg_query(ZD_MG_TIMED, uid);
}

bool zd_root_uid_should_umount(int32_t uid) {
    switch (g_root) {
        case ROOT_APATCH: return apatch_query(uid, false);
        case ROOT_KERNELSU: return ksu_should_umount(uid);
        case ROOT_MAGISK: return zd_mg_query(ZD_MG_DENIED, uid);
        default: return false;
    }
}

bool zd_root_uid_is_manager(int32_t uid) {
    switch (g_root) {
        case ROOT_APATCH: return uid_owns("/data/user_de/0/me.bmax.apatch", uid);
        case ROOT_KERNELSU: return ksu_is_manager(uid);
        case ROOT_MAGISK: return zd_mg_query(ZD_MG_MANAGER, uid);
        default: return false;
    }
}

bool zd_root_refresh(void) { return g_root == ROOT_MAGISK && zd_mg_refresh(); }

// KernelSU and APatch keep no snapshot here: every request asks them. Their policy file is watched
// so that an answer the shared cache holds goes away when a profile or a root grant changes.
static atomic_uint_fast64_t g_policy_gen;

const char *zd_root_policy_file(void) {
    switch (g_root) {
        case ROOT_MAGISK: return ZD_MAGISK_DB;
        case ROOT_KERNELSU: return ZD_KSU_ALLOWLIST;
        case ROOT_APATCH: return ZD_APATCH_CONFIG;
        default: return NULL;
    }
}

bool zd_root_policy_event(void) {
    if (g_root == ROOT_MAGISK) return zd_mg_refresh();
    if (g_root != ROOT_KERNELSU && g_root != ROOT_APATCH) return false;
    // Before the caller clears the cache: an answer still on its way is then not inserted.
    atomic_fetch_add(&g_policy_gen, 1);
    return true;
}

uint64_t zd_root_generation(void) {
    return g_root == ROOT_MAGISK ? zd_mg_generation() : atomic_load(&g_policy_gen);
}

bool zd_root_cacheable(void) { return g_root != ROOT_MAGISK || zd_mg_loaded(); }

static bool g_kernel_umount; // the owner chosen at start-up: true = the kernel unmounts

void zd_root_take_over_umount(void) {
    g_kernel_umount = false;
    if (g_root == ROOT_KERNELSU) ksu_set_kernel_umount(false);
}

void zd_root_hand_umount_to_kernel(void) {
    g_kernel_umount = true;
    if (g_root == ROOT_KERNELSU) ksu_set_kernel_umount(true);
}

// The manager or a late boot stage can flip kernel_umount back; called at namespace caching,
// Zygote restart and system_server start. One read when nothing changed.
void zd_root_reassert_umount(void) {
    if (g_root == ROOT_KERNELSU) ksu_set_kernel_umount(g_kernel_umount);
}
