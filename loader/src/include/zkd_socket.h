// Byte-stream and descriptor passing over the daemon's Unix sockets (C API).
// The wire format is the daemon's: native-endian integers, usize-prefixed strings,
// SCM_RIGHTS descriptors with a 4-byte (receive) or 1-byte (send) payload.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

/// Longest string read_string accepts (1 MiB).
#define ZKD_MAX_IPC_STRING_LEN ((size_t) 1024 * 1024)

/// Reads until `count` bytes or EOF; retries EINTR. Returns bytes read, or -1 on error.
ssize_t zkd_xread(int fd, void *buf, size_t count);

/// Writes `count` bytes (send() with MSG_NOSIGNAL, or write() on a non-socket). Returns bytes
/// written.
size_t zkd_xwrite(int fd, const void *buf, size_t count);

/// Fixed-width reads; 0 on a short read.
uint8_t zkd_read_u8(int fd);
uint32_t zkd_read_u32(int fd);
size_t zkd_read_usize(int fd);

/// Reads a usize-prefixed string into a new NUL-terminated buffer (free() it). Returns NULL for
/// an empty string, a length over ZKD_MAX_IPC_STRING_LEN, a short read or no memory; `*len`
/// (if given) is set to the length, 0 on NULL.
char *zkd_read_string(int fd, size_t *len);

bool zkd_write_u8(int fd, uint8_t val);
bool zkd_write_u32(int fd, uint32_t val);
bool zkd_write_usize(int fd, size_t val);
bool zkd_write_string(int fd, const char *str, size_t len);

/// Receives exactly one descriptor (CLOEXEC); -1 on any mismatch, closing whatever arrived.
int zkd_recv_fd(int sockfd);
// As zkd_recv_fd; *desync (if not NULL) is set when the 4-byte payload did not arrive whole
// (short read, EOF, error), i.e. the stream can no longer be parsed.
int zkd_recv_fd_sync(int sockfd, bool *desync);

/// Sends one descriptor with a 1-byte payload.
bool zkd_send_fd(int sockfd, int fd);

#ifdef __cplusplus
}
#endif
