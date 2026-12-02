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
        if (!ok) LOGE("Companion process failed: Failed to send 'no entry' reply");
        free(name);
        return ok;
    }
    LOGD("Companion entry point found for module `%s`", name);
    if (!zd_write_u8(fd, 1)) {
        LOGE("Companion process failed: Failed to send success reply");
        free(name);
        return false;
    }
    for (;;) {
        if (!zd_is_socket_alive(fd)) {
            LOGI("Daemon socket closed, terminating companion for `%s`.", name);
            break;
        }
        int client = zd_recv_fd_passfd(fd);
        if (client < 0) {
            LOGE("Companion process failed: Failed to receive client FD: %s", recv_error(client));
            free(name);
            return false;
        }
        LOGV("New companion request for module `%s` on fd=`%d`", name, client);
        // A disconnected client must not bring the companion down for every other app.
        if (!zd_write_u8(client, 1)) {
            LOGW("Failed to write ack to companion client for `%s`: %s", name, strerror(errno));
            close(client);
            continue;
        }
        struct client *c = malloc(sizeof(*c));
        if (c == NULL) abort();
        c->fd = client;
        c->entry = entry;
        if (!zd_thread(handle_client, c, HANDLER_STACK, NULL)) {
            LOGE("Failed to spawn companion handler thread for `%s`: %s", name, strerror(errno));
            close(client);
            free(c);
        }
    }
    free(name);
    return true;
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

struct zn_client {
    int fd;
    void (*cb)(int);
};

static void *zn_handle(void *arg) {
    struct zn_client c = *(struct zn_client *) arg;
    free(arg);
    // onModuleConnected owns and must close this fd itself (ZN API contract).
    if (c.cb) c.cb(c.fd);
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
        if (!ok) LOGE("ZN companion process failed: Failed to send 'no entry' reply");
        return ok;
    }
    void (*on_loaded)(void) = m->on_companion_loaded;
    void (*on_connected)(int) = m->on_module_connected;
    LOGD("ZN companion entry point found for `%s`", lib_path);
    if (!zd_write_u8(fd, 1)) {
        LOGE("ZN companion process failed: Failed to send success reply");
        return false;
    }
    if (on_loaded) on_loaded();
    // Each descriptor from the daemon is one connectCompanion() call of a module instance.
    for (;;) {
        if (!zd_is_socket_alive(fd)) {
            LOGI("Daemon socket closed, terminating ZN companion for `%s`.", lib_path);
            break;
        }
        int client = zd_recv_fd_passfd(fd);
        if (client < 0) {
            LOGE("ZN companion process failed: Failed to receive client FD: %s", recv_error(client));
            return false;
        }
        LOGV("New ZN companion request for `%s` on fd=%d", lib_path, client);
        uint8_t ack = 1;
        if (write(client, &ack, 1) != 1) {
            LOGE("Failed to write ack to ZN companion client for `%s`: fd=%d", lib_path, client);
            close(client);
            continue;
        }
        struct zn_client *c = malloc(sizeof(*c));
        if (c == NULL) abort();
        c->fd = client;
        c->cb = on_connected;
        if (!zd_thread(zn_handle, c, HANDLER_STACK, NULL)) {
            LOGE("Failed to spawn ZN companion handler thread for `%s`: %s", lib_path, strerror(errno));
            close(client);
            free(c);
        }
    }
    return true;
}

void zd_zn_companion_entry(const char *lib_path, int fd) {
    LOGI("ZN companion process started for `%s`, fd=%d", lib_path, fd);
    run_zn_companion(lib_path, fd);
    LOGI("ZN companion process exiting.");
}
