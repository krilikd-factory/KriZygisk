// companion.rs, zn_companion.rs and dl.rs: the companion processes. The daemon re-executes
// itself as `companion <fd>` (a Zygisk module's zygisk_companion_entry) or as
// `zn-companion <lib> <fd>` (a Zygisk Next module's zn_companion_module), holding one end of a
// socket pair; every client connection the daemon hands over arrives on it as a descriptor.
#include <android/dlext.h>
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "zd.h"

// Module code runs on these threads: the 2 MiB stack Rust gave them.
#define HANDLER_STACK (2 * 1024 * 1024)

// dl.rs: android_dlopen_ext into a fresh shared linker namespace whose search path is the
// library's directory, so a module and its dependencies stay isolated.
static void *ns_dlopen(const char *path, int flags) {
    char *dir = path_parent(path);
    if (dir == NULL || dir[0] == '\0') {
        free(dir);
        dir = xstrdup("/");
    }
    android_dlextinfo info;
    memset(&info, 0, sizeof(info));
    typedef struct android_namespace_t *(*create_ns_fn)(const char *, const char *, const char *,
                                                       uint64_t, const char *,
                                                       struct android_namespace_t *, const void *);
    create_ns_fn create = (create_ns_fn) dlsym(RTLD_DEFAULT, "__loader_android_create_namespace");
    if (create != NULL) {
        struct android_namespace_t *ns =
                create(path, dir, NULL, 2 /* ANDROID_NAMESPACE_TYPE_SHARED */, NULL, NULL,
                       (const void *) android_dlopen_ext);
        if (ns != NULL) {
            info.flags = ANDROID_DLEXT_USE_NAMESPACE;
            info.library_namespace = ns;
            LOGD("Opened %s with new linker namespace %p", path, (void *) ns);
        } else {
            LOGW("Failed to create linker namespace for %s", path);
        }
    } else {
        LOGW("Could not find __loader_android_create_namespace function.");
    }
    free(dir);
    // A companion process loads this one module: as ART does for an app, let a module built
    // for 4 KB pages load on a 16 KB page kernel. 4 KB kernels: unchanged.
    zd_16kb_appcompat(sysconf(_SC_PAGESIZE));
    void *h = android_dlopen_ext(path, flags, &info);
    if (h == NULL) {
        const char *err = dlerror();
        LOGE("dlopen failed for %s: %s", path, err ? err : "unknown dlopen error");
    }
    return h;
}

// ---------------------------------------------------------------------------------------------
// companion.rs

typedef void (*companion_entry_fn)(int);

// One client connection for a module's entry (Zygisk) or onModuleConnected (ZN, may be NULL).
struct client {
    int fd;
    companion_entry_fn entry;
};

static void *handle_client(void *arg) {
    struct client c = *(struct client *) arg;
    free(arg);
    struct stat st0, st1;
    bool pre = fstat(c.fd, &st0) == 0;
    c.entry(c.fd);
    // Close the descriptor only if it is still the socket handed to the module: a module that
    // closed it may have had the number reused for something else.
    if (pre) {
        if (fstat(c.fd, &st1) == 0 && st0.st_dev == st1.st_dev && st0.st_ino == st1.st_ino)
            close(c.fd);
    } else {
        close(c.fd);
    }
    return NULL;
}

static const char *recv_error(int r) {
    return r == -2 ? "0 bytes read" : r == -3 ? "bad control message" : strerror(errno);
}

// Both companions after loading: the success reply, `loaded` (ZN), then one thread per client
// descriptor the daemon hands over, until the daemon's end closes. `what` names it in the logs.
static bool serve(int fd, const char *failed, const char *what, const char *name,
                  void (*loaded)(void), void *(*thread)(void *), companion_entry_fn fn) {
    if (!zd_write_u8(fd, 1)) {
        LOGE("%s: Failed to send success reply", failed);
        return false;
    }
    if (loaded) loaded();
    for (;;) {
        if (!zd_is_socket_alive(fd)) {
            LOGI("Daemon socket closed, terminating %s for `%s`.", what, name);
            return true;
        }
        int client = zd_recv_fd_passfd(fd);
        if (client < 0) {
            LOGE("%s: Failed to receive client FD: %s", failed, recv_error(client));
            return false;
        }
        LOGV("New %s request for `%s` on fd=%d", what, name, client);
        // A disconnected client must not bring the companion down for every other app.
        if (!zd_write_u8(client, 1)) {
            LOGW("Failed to write ack to %s client for `%s`: %s", what, name, strerror(errno));
            close(client);
            continue;
        }
        struct client *c = malloc(sizeof(*c));
        if (c == NULL) abort();
        c->fd = client;
        c->entry = fn;
        if (!zd_thread(thread, c, HANDLER_STACK, NULL)) {
            LOGE("Failed to spawn %s handler thread for `%s`: %s", what, name, strerror(errno));
            close(client);
            free(c);
        }
    }
}

static bool run_companion(int fd) {
    size_t nlen;
    char *name = zd_read_string(fd, &nlen);
    if (name == NULL) {
        LOGE("Companion process failed: Failed to read module name");
        return false;
    }
    int lib = zd_recv_fd_passfd(fd);
    if (lib < 0) {
        LOGE("Companion process failed: Failed to receive library FD: %s", recv_error(lib));
        free(name);
        return false;
    }
    char path[64];
    snprintf(path, sizeof(path), "/proc/self/fd/%d", lib);
    void *h = ns_dlopen(path, RTLD_NOW);
    close(lib);
    companion_entry_fn entry = h ? (companion_entry_fn) dlsym(h, "zygisk_companion_entry") : NULL;
    if (h == NULL) {
        zd_write_u8(fd, 0);
        LOGE("Companion process failed: Failed to load module `%s`", name);
        free(name);
        return false;
    }
    if (entry == NULL) {
        LOGD("Module `%s` has no companion entry point.", name);
        bool ok = zd_write_u8(fd, 0);
        if (!ok) LOGE("%s: Failed to send 'no entry' reply", "Companion process failed");
        free(name);
        return ok;
    }
    LOGD("Companion entry point found for module `%s`", name);
    bool ok = serve(fd, "Companion process failed", "companion", name, NULL, handle_client, entry);
    free(name);
    return ok;
}

void zd_companion_entry(int fd) {
    LOGI("Companion process started with fd=%d", fd);
    run_companion(fd);
    LOGI("Companion process exiting.");
}

// ---------------------------------------------------------------------------------------------
// zn_companion.rs: struct ZygiskNextCompanionModule (zygisk_next_api.h)

struct zn_companion_module {
    int target_api_version;
    void (*on_companion_loaded)(void);
    void (*on_module_connected)(int fd);
};

static void *zn_handle(void *arg) {
    struct client c = *(struct client *) arg;
    free(arg);
    // onModuleConnected owns and must close this fd itself (ZN API contract).
    if (c.entry) c.entry(c.fd);
    else close(c.fd);
    return NULL;
}

static bool run_zn_companion(const char *lib_path, int fd) {
    void *h = ns_dlopen(lib_path, RTLD_NOW);
    if (h == NULL) {
        zd_write_u8(fd, 0);
        LOGE("ZN companion process failed: Failed to load ZN companion `%s`", lib_path);
        return false;
    }
    const struct zn_companion_module *m = dlsym(h, "zn_companion_module");
    if (m == NULL) {
        LOGD("ZN module `%s` has no companion entry point.", lib_path);
        bool ok = zd_write_u8(fd, 0);
        if (!ok) LOGE("%s: Failed to send 'no entry' reply", "ZN companion process failed");
        return ok;
    }
    LOGD("ZN companion entry point found for `%s`", lib_path);
    // Each descriptor from the daemon is one connectCompanion() call of a module instance.
    return serve(fd, "ZN companion process failed", "ZN companion", lib_path,
                 m->on_companion_loaded, zn_handle, m->on_module_connected);
}

void zd_zn_companion_entry(const char *lib_path, int fd) {
    LOGI("ZN companion process started for `%s`, fd=%d", lib_path, fd);
    run_zn_companion(lib_path, fd);
    LOGI("ZN companion process exiting.");
}
