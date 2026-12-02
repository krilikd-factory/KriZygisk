// root_impl/{mod,apatch,kernelsu,magisk}.rs: which root solution is active, detected once at
// startup, and its answers about uids (root grant, DenyList/umount list, manager).
#include <dirent.h>
#include <errno.h>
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
    static const char *const n[] = {"None", "TooOld", "Multiple", "APatch", "KernelSU", "Magisk"};
    return r >= 0 && r <= ROOT_MAGISK ? n[r] : "None";
}

int zd_root_get(void) { return g_root; }

static bool uid_owns(const char *path, int32_t uid) {
    struct stat st;
    return stat(path, &st) == 0 && st.st_uid == (uid_t) uid;
}

// ---------------------------------------------------------------------------------------------
// APatch

enum { V_NONE, V_SUPPORTED, V_TOO_OLD };

static int apatch_detect(void) {
    char *argv[] = {"apd", "-V", NULL};
    size_t n;
    char *out = zd_run_capture("apd", argv, STDIO_INHERIT, &n);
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

// /data/adb/ap/package_config: a header row, then "pkg,exclude,allow,uid,...". Any unreadable
// or non-UTF-8 content fails the whole read (as BufRead::read_line did).
static bool apatch_query(int32_t uid, bool want_allow) {
    size_t n;
    char *text = read_text("/data/adb/ap/package_config", &n);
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
#define KSU_IOCTL_UID_GRANTED_ROOT 0xC0004B08u
#define KSU_IOCTL_UID_SHOULD_UMOUNT 0xC0004B09u
#define KSU_IOCTL_GET_MANAGER_UID 0x80004B0Au
#define KSU_IOCTL_SET_FEATURE 0x40004B0Eu
#define KSU_FEATURE_KERNEL_UMOUNT 1u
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

static int init_driver_fd(void) {
    int fd = scan_driver_fd();
    if (fd >= 0) return fd;
    fd = -1;
    syscall(SYS_reboot, KSU_INSTALL_MAGIC1, KSU_INSTALL_MAGIC2, 0, &fd);
    return fd >= 0 ? fd : -1;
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
    int fd = init_driver_fd();
    if (fd >= 0) {
        struct {
            uint32_t version, flags, features;
        } cmd = {0, 0, 0};
        ksu_fd = fd;
        if (ksu_ioctl(KSU_IOCTL_GET_INFO, &cmd) && (int32_t) cmd.version > 0) {
            int r = ksu_classify((int32_t) cmd.version);
            if (r != V_NONE) return r;
        }
        ksu_fd = -1;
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
        return ksu_ioctl(KSU_IOCTL_GET_MANAGER_UID, &c) && (uint32_t) uid == c.uid;
    }
    if (ksu_manager_uid) {
        uint32_t manager = 0, ok = 0;
        prctl(KERNEL_SU_OPTION, CMD_GET_MANAGER_UID, &manager, 0, &ok);
        if (ok == (uint32_t) KERNEL_SU_OPTION) return (uint32_t) uid == manager;
    }
    return uid_owns(ksu_next ? "/data/user_de/0/com.rifsxd.ksunext" : "/data/user_de/0/me.weishu.kernelsu", uid);
}

static void ksu_set_kernel_umount(bool on) {
    if (ksu_version == V_NONE || ksu_fd < 0) return;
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
// Magisk

static const char *magisk_pkg; // the detected variant's package

static char *magisk(char *const *argv) { return zd_run_capture("magisk", argv, STDIO_NULL, NULL); }

static int magisk_detect(void) {
    char *argv[] = {"magisk", "-V", NULL};
    char *out = magisk(argv);
    if (out == NULL) return V_NONE;
    const char *p = out;
    size_t n = strlen(out);
    trim(&p, &n);
    int64_t v;
    bool ok = parse_int(p, n, INT32_MIN, INT32_MAX, &v);
    free(out);
    if (!ok) return V_NONE;
    // As a side effect of a successful version check, the variant is cached.
    char *argv2[] = {"magisk", "-v", NULL};
    char *var = magisk(argv2);
    magisk_pkg = "com.topjohnwu.magisk";
    if (var && strstr(var, "alpha")) {
        LOGI("Detected Magisk variant: %s", "alpha");
        magisk_pkg = "io.github.vvb2060.magisk";
    } else if (var && strstr(var, "kitsune")) {
        LOGI("Detected Magisk variant: %s", "kitsune");
        magisk_pkg = "io.github.huskydg.magisk";
    } else {
        LOGI("Detected official Magisk variant.");
    }
    free(var);
    return v >= MIN_MAGISK_VERSION ? V_SUPPORTED : V_TOO_OLD;
}

static bool magisk_sqlite_nonempty(const char *query) {
    char *argv[] = {"magisk", "--sqlite", (char *) query, NULL};
    char *out = magisk(argv);
    if (out == NULL) return false;
    const char *p = out;
    size_t n = strlen(out);
    trim(&p, &n);
    free(out);
    return n != 0;
}

static bool magisk_granted_root(int32_t uid) {
    char q[96];
    snprintf(q, sizeof(q), "SELECT 1 FROM policies WHERE uid=%d AND policy=2 LIMIT 1", uid);
    return magisk_sqlite_nonempty(q);
}

static bool magisk_should_umount(int32_t uid) {
    char u[16];
    snprintf(u, sizeof(u), "%d", uid);
    char *argv[] = {"pm", "list", "packages", "--uid", u, NULL};
    char *list = zd_run_capture("pm", argv, STDIO_NULL, NULL);
    if (list == NULL) return false;
    char *pkg = NULL;
    const char *cur = list, *end = list + strlen(list), *l;
    size_t len;
    while (next_line(&cur, end, &l, &len)) {
        trim(&l, &len);
        if (starts_lit(l, len, "package:")) {
            const char *s = l + 8, *sp = memchr(s, ' ', len - 8);
            pkg = xstrndup(s, sp ? (size_t) (sp - s) : len - 8);
            break;
        }
    }
    free(list);
    if (pkg == NULL) return false;
    char *q = xasprintf("SELECT 1 FROM denylist WHERE package_name=\"%s\" LIMIT 1", pkg);
    bool r = magisk_sqlite_nonempty(q);
    free(q);
    free(pkg);
    return r;
}

static bool magisk_is_manager(int32_t uid) {
    // The 'requester' package from the database first, the cached variant as the fallback.
    char *argv[] = {"magisk", "--sqlite", "SELECT value FROM strings WHERE key=\"requester\" LIMIT 1", NULL};
    char *out = magisk(argv);
    if (out != NULL) {
        const char *p = out;
        size_t n = strlen(out);
        trim(&p, &n);
        if (starts_lit(p, n, "value=")) {
            char *path = xasprintf("/data/user_de/0/%.*s", (int) (n - 6), p + 6);
            struct stat st;
            bool have = stat(path, &st) == 0;
            free(path);
            if (have) {
                free(out);
                return st.st_uid == (uid_t) uid;
            }
        }
        free(out);
    }
    if (magisk_pkg != NULL) {
        char *path = xasprintf("/data/user_de/0/%s", magisk_pkg);
        struct stat st;
        bool have = stat(path, &st) == 0;
        free(path);
        if (have) return st.st_uid == (uid_t) uid;
    }
    LOGD("Could not determine Magisk manager UID.");
    return false;
}

// ---------------------------------------------------------------------------------------------
// Dispatch

void zd_root_setup(void) {
    int ap = apatch_detect();
    ksu_version = ksu_detect();
    int mg = magisk_detect();
    int count = (ap != V_NONE) + (ksu_version != V_NONE) + (mg != V_NONE);
    if (count > 1) g_root = ROOT_MULTIPLE;
    else if (ap != V_NONE) g_root = ap == V_SUPPORTED ? ROOT_APATCH : ROOT_TOO_OLD;
    else if (ksu_version != V_NONE) g_root = ksu_version == V_SUPPORTED ? ROOT_KERNELSU : ROOT_TOO_OLD;
    else if (mg != V_NONE) g_root = mg == V_SUPPORTED ? ROOT_MAGISK : ROOT_TOO_OLD;
    else g_root = ROOT_NONE;
}

bool zd_root_uid_granted_root(int32_t uid) {
    switch (g_root) {
        case ROOT_APATCH: return apatch_query(uid, true);
        case ROOT_KERNELSU: return ksu_granted_root(uid);
        case ROOT_MAGISK: return magisk_granted_root(uid);
        default: return false;
    }
}

bool zd_root_uid_should_umount(int32_t uid) {
    switch (g_root) {
        case ROOT_APATCH: return apatch_query(uid, false);
        case ROOT_KERNELSU: return ksu_should_umount(uid);
        case ROOT_MAGISK: return magisk_should_umount(uid);
        default: return false;
    }
}

bool zd_root_uid_is_manager(int32_t uid) {
    switch (g_root) {
        case ROOT_APATCH: return uid_owns("/data/user_de/0/me.bmax.apatch", uid);
        case ROOT_KERNELSU: return ksu_is_manager(uid);
        case ROOT_MAGISK: return magisk_is_manager(uid);
        default: return false;
    }
}

void zd_root_take_over_umount(void) {
    if (g_root == ROOT_KERNELSU) ksu_set_kernel_umount(false);
}

void zd_root_hand_umount_to_kernel(void) {
    if (g_root == ROOT_KERNELSU) ksu_set_kernel_umount(true);
}
