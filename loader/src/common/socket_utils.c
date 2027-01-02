#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

#include "logging.hpp"
#include "zkd_socket.h"

ssize_t zkd_xread(int fd, void *buf, size_t count) {
    size_t read_sz = 0;
    ssize_t ret;
    // recv(), like send() in zkd_xwrite, is not counted in the syscr/rchar of /proc/self/io, so
    // daemon replies leave no trace in an app's read count. Pipes and files fall back to read().
    bool use_read = false;
    if (count == 0) return 0;  // recv() with length 0 waits on an empty socket, read() does not
    do {
        unsigned char *p = (unsigned char *) buf + read_sz;
        ret = use_read ? read(fd, p, count - read_sz) : recv(fd, p, count - read_sz, 0);
        if (ret < 0) {
            if (!use_read && errno == ENOTSOCK) {
                use_read = true;
                continue;
            }
            if (errno == EINTR) continue;
            PLOGE("read");
            return ret;
        }
        read_sz += (size_t) ret;
    } while (read_sz != count && ret != 0);
    if (read_sz != count) {
        PLOGE("read (%zu != %zu)", count, read_sz);
    }
    return (ssize_t) read_sz;
}

size_t zkd_xwrite(int fd, const void *buf, size_t count) {
    size_t write_sz = 0;
    ssize_t ret;
    bool use_write = false;
    do {
        if (!use_write) {
            ret = send(fd, (const unsigned char *) buf + write_sz, count - write_sz, MSG_NOSIGNAL);
            if (ret < 0 && errno == ENOTSOCK) {
                use_write = true;
                continue;
            }
        } else {
            ret = write(fd, (const unsigned char *) buf + write_sz, count - write_sz);
        }
        if (ret < 0) {
            if (errno == EINTR) continue;
            PLOGE("write");
            return write_sz;
        }
        write_sz += (size_t) ret;
    } while (write_sz != count && ret != 0);
    if (write_sz != count) {
        PLOGE("write (%zu != %zu)", count, write_sz);
    }
    return write_sz;
}

static ssize_t xrecvmsg(int sockfd, struct msghdr *msg, int flags) {
    ssize_t rec;
    do {
        rec = recvmsg(sockfd, msg, flags | MSG_CMSG_CLOEXEC);
    } while (rec < 0 && errno == EINTR);
    if (rec < 0) PLOGE("recvmsg");
    return rec;
}

static void close_attached_fds(struct msghdr *msg) {
    for (struct cmsghdr *cmsg = CMSG_FIRSTHDR(msg); cmsg != NULL; cmsg = CMSG_NXTHDR(msg, cmsg)) {
        if (cmsg->cmsg_level == SOL_SOCKET && cmsg->cmsg_type == SCM_RIGHTS &&
            cmsg->cmsg_len >= CMSG_LEN(0)) {
            size_t nfds = (cmsg->cmsg_len - CMSG_LEN(0)) / sizeof(int);
            const unsigned char *raw = (const unsigned char *) CMSG_DATA(cmsg);
            for (size_t i = 0; i < nfds; ++i) {
                int fd = -1;
                memcpy(&fd, raw + i * sizeof(int), sizeof(int));
                if (fd >= 0) close(fd);
            }
        }
    }
}

// Receives `cnt` descriptors into `cmsgbuf`; returns a pointer to them, or NULL (closing
// whatever arrived) when the payload or the control header is not exactly what was expected.
static void *recv_fds(int sockfd, char *cmsgbuf, size_t bufsz, int cnt, bool *desync) {
    // The payload must match the size the daemon sends (sizeof(int) = 4 bytes).
    int dummy_data = 0;
    memset(cmsgbuf, 0, bufsz);

    struct iovec iov = {
        .iov_base = &dummy_data,
        .iov_len = sizeof(dummy_data),
    };
    struct msghdr msg = {
        .msg_name = NULL,
        .msg_namelen = 0,
        .msg_iov = &iov,
        .msg_iovlen = 1,
        .msg_control = cmsgbuf,
        .msg_controllen = bufsz,
        .msg_flags = 0,
    };

    ssize_t rec = xrecvmsg(sockfd, &msg, MSG_WAITALL);
    if (desync) *desync = rec != (ssize_t) sizeof(dummy_data);

    // --- IO failed or stream desync ---
    if (rec != (ssize_t) sizeof(dummy_data)) {
        PLOGE("recv_fds: IO failure. Read %zd bytes, expected %zu", rec, sizeof(dummy_data));
        if (rec >= 0) close_attached_fds(&msg);   // a 0-byte DGRAM can still carry fds
        return NULL;
    }

    struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);

    // --- No headers received ---
    if (cmsg == NULL) {
        // MSG_CTRUNC tells the two cases apart: the peer attached descriptors and the
        // kernel refused to install them, typically an SELinux denial on the file being
        // passed, versus the peer having attached none at all.
        LOGE("recv_fds: No control headers received. msg_controllen=%zu, %s",
             (size_t) msg.msg_controllen,
             (msg.msg_flags & MSG_CTRUNC) ? "the kernel dropped the descriptors"
                                          : "the peer attached none");
        return NULL;
    }

    if (msg.msg_flags & MSG_CTRUNC) {
        LOGE("recv_fds: control message truncated (MSG_CTRUNC)");
        close_attached_fds(&msg);
        return NULL;
    }

    size_t expected_cmsg_len = CMSG_LEN(sizeof(int) * (size_t) cnt);
    if (cmsg->cmsg_level != SOL_SOCKET || cmsg->cmsg_type != SCM_RIGHTS ||
        cmsg->cmsg_len != expected_cmsg_len) {
        LOGE("recv_fds: Invalid CMSG header (level=%d, type=%d, len=%zu, exp_len=%zu)",
             cmsg->cmsg_level, cmsg->cmsg_type, (size_t) cmsg->cmsg_len, expected_cmsg_len);
        close_attached_fds(&msg);
        return NULL;
    }

    return CMSG_DATA(cmsg);
}

#define READ_EXACT_OR(type, fd, fail)                                                              \
    do {                                                                                           \
        type res_;                                                                                 \
        return (sizeof(type) == (size_t) zkd_xread((fd), &res_, sizeof(type))) ? res_ : (fail);    \
    } while (0)

uint8_t zkd_read_u8(int fd) { READ_EXACT_OR(uint8_t, fd, 0); }

uint32_t zkd_read_u32(int fd) { READ_EXACT_OR(uint32_t, fd, 0); }

size_t zkd_read_usize(int fd) { READ_EXACT_OR(size_t, fd, 0); }

bool zkd_write_u8(int fd, uint8_t val) { return sizeof(val) == zkd_xwrite(fd, &val, sizeof(val)); }

bool zkd_write_u32(int fd, uint32_t val) {
    return sizeof(val) == zkd_xwrite(fd, &val, sizeof(val));
}

bool zkd_write_usize(int fd, size_t val) {
    return sizeof(val) == zkd_xwrite(fd, &val, sizeof(val));
}

char *zkd_read_string(int fd, size_t *out_len) {
    if (out_len) *out_len = 0;
    size_t len = zkd_read_usize(fd);
    if (len == 0) return NULL;
    if (len > ZKD_MAX_IPC_STRING_LEN) {
        LOGE("read_string: length %zu exceeds max %zu", len, ZKD_MAX_IPC_STRING_LEN);
        return NULL;
    }
    char *str = malloc(len + 1);
    if (str == NULL) return NULL;
    if (zkd_xread(fd, str, len) != (ssize_t) len) {
        free(str);
        return NULL;
    }
    str[len] = '\0';
    if (out_len) *out_len = len;
    return str;
}

bool zkd_write_string(int fd, const char *str, size_t len) {
    return zkd_write_usize(fd, len) && len == zkd_xwrite(fd, str, len);
}

int zkd_recv_fd(int sockfd) { return zkd_recv_fd_sync(sockfd, NULL); }

int zkd_recv_fd_sync(int sockfd, bool *desync) {
    char cmsgbuf[CMSG_SPACE(sizeof(int))];

    void *data = recv_fds(sockfd, cmsgbuf, sizeof(cmsgbuf), 1, desync);
    if (data == NULL) return -1;

    int result = -1;
    memcpy(&result, data, sizeof(int));
    return result;
}

bool zkd_send_fd(int sockfd, int fd) {
    if (fd < 0) {
        errno = EBADF;
        return false;
    }

    uint8_t dummy = 1;
    struct iovec iov = {
        .iov_base = &dummy,
        .iov_len = sizeof(dummy),
    };
    union {
        char buf[CMSG_SPACE(sizeof(int))];
        struct cmsghdr align;
    } control;
    memset(&control, 0, sizeof(control));
    struct msghdr msg = {
        .msg_name = NULL,
        .msg_namelen = 0,
        .msg_iov = &iov,
        .msg_iovlen = 1,
        .msg_control = control.buf,
        .msg_controllen = sizeof(control.buf),
        .msg_flags = 0,
    };
    struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
    cmsg->cmsg_level = SOL_SOCKET;
    cmsg->cmsg_type = SCM_RIGHTS;
    cmsg->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(cmsg), &fd, sizeof(int));
    msg.msg_controllen = cmsg->cmsg_len;

    ssize_t ret;
    do {
        ret = sendmsg(sockfd, &msg, MSG_NOSIGNAL);
    } while (ret < 0 && errno == EINTR);
    if (ret != (ssize_t) sizeof(dummy)) {
        if (ret >= 0) errno = EIO;
        return false;
    }
    return true;
}
