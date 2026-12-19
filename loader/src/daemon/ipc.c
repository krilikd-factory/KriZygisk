// The daemon's side of the wire format (utils.rs UnixStreamExt, passfd, fdpass.rs) and the
// socket helpers of utils.rs.
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/xattr.h>
#include <unistd.h>

#include "zd.h"

bool zd_read_exact(int fd, void *buf, size_t n) {
    size_t off = 0;
    while (off < n) {
        ssize_t r = read(fd, (char *) buf + off, n - off);
        if (r < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (r == 0) {
            errno = 0;
            return false;
        }
        off += (size_t) r;
    }
    return true;
}

bool zd_read_u8(int fd, uint8_t *v) { return zd_read_exact(fd, v, sizeof(*v)); }
bool zd_read_u32(int fd, uint32_t *v) { return zd_read_exact(fd, v, sizeof(*v)); }
bool zd_read_usize(int fd, size_t *v) { return zd_read_exact(fd, v, sizeof(*v)); }

char *zd_read_string(int fd, size_t *len) {
    size_t n;
    if (!zd_read_usize(fd, &n)) return NULL;
    if (n > ZD_MAX_IPC_STRING_LEN) {
        LOGW("IPC string length %zu exceeds limit %d", n, ZD_MAX_IPC_STRING_LEN);
        errno = EMSGSIZE;
        return NULL;
    }
    char *s = malloc(n + 1);
    if (s == NULL) return NULL;
    if (!zd_read_exact(fd, s, n)) {
        free(s);
        return NULL;
    }
    s[n] = '\0';
    if (!utf8_valid(s, n)) {
        free(s);
        errno = EILSEQ;
        return NULL;
    }
    if (len) *len = n;
    return s;
}

bool zd_write_all(int fd, const void *buf, size_t n) {
    size_t off = 0;
    bool use_write = false;
    while (off < n) {
        ssize_t w = use_write ? write(fd, (const char *) buf + off, n - off)
                              : send(fd, (const char *) buf + off, n - off, MSG_NOSIGNAL);
        if (w < 0) {
            if (!use_write && errno == ENOTSOCK) {
                use_write = true;
                continue;
            }
            if (errno == EINTR) continue;
            return false;
        }
        if (w == 0) {
            errno = EPIPE;
            return false;
        }
        off += (size_t) w;
    }
    return true;
}

bool zd_write_u8(int fd, uint8_t v) { return zd_write_all(fd, &v, sizeof(v)); }
bool zd_write_u32(int fd, uint32_t v) { return zd_write_all(fd, &v, sizeof(v)); }
bool zd_write_usize(int fd, size_t v) { return zd_write_all(fd, &v, sizeof(v)); }

bool zd_write_string(int fd, const char *s, size_t n) {
    return zd_write_usize(fd, n) && zd_write_all(fd, s, n);
}

bool zd_send_fd(int sock, int fd) {
    int payload = 0;
    struct iovec iov = {&payload, sizeof(payload)};
    union {
        char buf[CMSG_SPACE(sizeof(int))];
        struct cmsghdr align;
    } u;
    memset(&u, 0, sizeof(u));
    struct msghdr msg = {0};
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = u.buf;
    msg.msg_controllen = sizeof(u.buf);
    struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(c), &fd, sizeof(int));
    ssize_t r;
    do {
        r = sendmsg(sock, &msg, MSG_NOSIGNAL);
    } while (r < 0 && errno == EINTR);
    return r >= 0;
}

static void close_rights(struct msghdr *msg) {
    for (struct cmsghdr *c = CMSG_FIRSTHDR(msg); c != NULL; c = CMSG_NXTHDR(msg, c)) {
        if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS || c->cmsg_len < CMSG_LEN(0))
            continue;
        size_t nfds = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
        for (size_t i = 0; i < nfds; i++) {
            int fd;
            memcpy(&fd, CMSG_DATA(c) + i * sizeof(int), sizeof(int));
            if (fd >= 0) close(fd);
        }
    }
}

int zd_recv_fd_passfd(int sock) {
    int payload = -1;
    struct iovec iov = {&payload, sizeof(payload)};
    union {
        char buf[256];
        struct cmsghdr align;
    } u;
    memset(&u, 0, sizeof(u));
    struct msghdr msg = {0};
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = u.buf;
    msg.msg_controllen = CMSG_SPACE(sizeof(int));
    ssize_t r;
    do {
        r = recvmsg(sock, &msg, MSG_CMSG_CLOEXEC);
    } while (r < 0 && errno == EINTR);
    if (r == 0) {
        close_rights(&msg);
        return -2;
    }
    if (r < 0) return -1;
    struct cmsghdr *c = msg.msg_controllen >= sizeof(struct cmsghdr) ? CMSG_FIRSTHDR(&msg) : NULL;
    if (c == NULL || c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS ||
        msg.msg_controllen != CMSG_SPACE(sizeof(int))) {
        close_rights(&msg);
        errno = EBADMSG;
        return -3;
    }
    int fd;
    memcpy(&fd, CMSG_DATA(c), sizeof(int));
    return fd;
}

int zd_recv_fd_cloexec(int sock) {
    uint8_t dummy = 0;
    struct iovec iov = {&dummy, 1};
    union {
        char buf[64];
        struct cmsghdr align;
    } u;
    memset(&u, 0, sizeof(u));
    struct msghdr msg = {0};
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = u.buf;
    msg.msg_controllen = CMSG_SPACE(sizeof(int));
    ssize_t n;
    do {
        n = recvmsg(sock, &msg, MSG_CMSG_CLOEXEC);
    } while (n < 0 && errno == EINTR);
    if (n < 0) return -1;
    int received = -1;
    bool overflow = false;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&msg); c != NULL; c = CMSG_NXTHDR(&msg, c)) {
        if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS || c->cmsg_len < CMSG_LEN(0))
            continue;
        size_t nfds = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
        for (size_t i = 0; i < nfds; i++) {
            int fd;
            memcpy(&fd, CMSG_DATA(c) + i * sizeof(int), sizeof(int));
            if (fd < 0) continue;
            if (received < 0) {
                received = fd;
            } else {
                overflow = true;
                close(fd);
            }
        }
    }
    // Checked after the walk: descriptors that came with a zero-length datagram are installed
    // already and must be closed.
    if (n == 0) {
        if (received >= 0) close(received);
        return -2;
    }
    if ((msg.msg_flags & MSG_CTRUNC) || overflow || received < 0) {
        if (received >= 0) close(received);
        errno = EBADMSG;
        return -3;
    }
    return received;
}

int64_t zd_peer_uid(int fd) {
    struct ucred cred;
    socklen_t len = sizeof(cred);
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0) return -1;
    return (int64_t) cred.uid;
}

void zd_set_timeouts(int fd, int ms) {
    struct timeval tv = {ms / 1000, (ms % 1000) * 1000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

bool zd_is_socket_alive(int fd) {
    struct pollfd p = {fd, POLLIN, 0};
    for (;;) {
        int r = poll(&p, 1, 0);
        if (r < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        return (p.revents & ~POLLIN) == 0;
    }
}

// Note: with len == 0 write_file issues no write(), so the "reset" after the listener is
// created leaves u:r:zygote:s0 in place for later sockets (socketpairs handed to zygote).
// The Rust daemon behaved the same way and devices run with it; a real reset would relabel
// those socketpairs into the root domain, which needs device testing first. Kept as is.
bool zd_set_socket_create_context(const char *ctx, size_t len) {
    if (write_file("/proc/thread-self/attr/sockcreate", ctx, len)) return true;
    char path[64];
    snprintf(path, sizeof(path), "/proc/self/task/%d/attr/sockcreate", (int) gettid());
    return write_file(path, ctx, len);
}

static bool fill_addr(const char *path, struct sockaddr_un *a, socklen_t *len) {
    size_t n = strlen(path);
    memset(a, 0, sizeof(*a));
    a->sun_family = AF_UNIX;
    if (n >= sizeof(a->sun_path)) {
        errno = ENAMETOOLONG;
        return false;
    }
    memcpy(a->sun_path, path, n);
    *len = (socklen_t) (offsetof(struct sockaddr_un, sun_path) + n + 1);
    return true;
}

int zd_unix_listener(const char *path) {
    struct sockaddr_un a;
    socklen_t alen;
    if (!fill_addr(path, &a, &alen)) return -1;
    // CLOEXEC: companions are started with fork+exec and must not inherit the listener.
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    // A live listener is another daemon of this ABI: never unlink it out from under its clients.
    // This, not a file lock held for the daemon's lifetime, keeps a second instance out once the
    // first is serving (a held flock names the daemon's PID in the world-readable /proc/locks).
    // A refused connect leaves an AF_UNIX socket unconnected, so the same descriptor binds below.
    if (connect(fd, (struct sockaddr *) &a, alen) == 0) {
        close(fd);
        errno = EADDRINUSE;
        return -1;
    }
    unlink(path);
    if (bind(fd, (struct sockaddr *) &a, alen) != 0 || listen(fd, 128) != 0) {
        int e = errno;
        close(fd);
        errno = e;
        return -1;
    }
    // The AOSP zygote_socket type lets zygote and system_server connect on an enforcing device
    // without a custom type; set directly, as chcon does.
    static const char label[] = "u:object_r:zygote_socket:s0";
    if (lsetxattr(path, "security.selinux", label, sizeof(label), 0) != 0)
        LOGW("labelling %s as zygote_socket failed: %s", path, strerror(errno));
    // Open by DAC so a late-injected system_server reaches it as uid 1000. The gate is the
    // 0550 system:system parent directory, the label and the per-action SO_PEERCRED checks.
    if (chmod(path, 0777) != 0) LOGW("chmod 777 on %s failed: %s", path, strerror(errno));
    return fd;
}

bool zd_unix_datagram_sendto(const char *path, const void *buf, size_t n) {
    size_t clen = 0;
    char *attr = read_text("/proc/self/attr/current", &clen);
    const char *c = attr ? attr : "";
    trim(&c, &clen);
    zd_set_socket_create_context(c, clen);
    free(attr);
    bool ok = false;
    struct sockaddr_un a;
    socklen_t alen;
    if (fill_addr(path, &a, &alen)) {
        int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (fd >= 0) {
            ok = connect(fd, (struct sockaddr *) &a, alen) == 0 &&
                 sendto(fd, buf, n, 0, (struct sockaddr *) &a, alen) >= 0;
            int e = errno;
            close(fd);
            errno = e;
        }
    }
    int e = errno;
    zd_set_socket_create_context("", 0);
    errno = e;
    return ok;
}

void zd_get_property(const char *name, char out[92]) {
    char buf[PROP_VALUE_MAX + 1] = {0};
    int len = __system_property_get(name, buf);
    if (len <= 0) {
        out[0] = '\0';
        return;
    }
    if (len > 91) len = 91;
    memcpy(out, buf, (size_t) len);
    out[len] = '\0';
}
