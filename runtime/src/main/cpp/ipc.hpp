#pragma once

// Wire protocol between the loader (target process) and the root companion.
//
// request : u32 magic | u32 package_len | package bytes (no NUL)
// response: u32 magic | i32 status
//           if status == OK:
//             u32 module_dir_len | module_dir bytes
//             u32 props_len      | module.prop bytes
//             u32 dex_count
//             dex_count * ( u32 size | dex bytes )
//
// All integers are host endian: both ends always run on the same device and ABI.

#include <stdint.h> // NOLINT(*-deprecated-headers)
#include <stddef.h> // NOLINT(*-deprecated-headers)
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>

#define ZL_REQ_MAGIC 0x315a4c44u  // "DLZ1"
#define ZL_RES_MAGIC 0x315a4c52u  // "RLZ1"

#define ZL_STATUS_OK 0
#define ZL_STATUS_DISABLED 1
#define ZL_STATUS_ERROR 2

#define ZL_MAX_PACKAGE_LEN 256
#define ZL_MAX_DIR_LEN 4096
#define ZL_MAX_PROPS_SIZE (64u * 1024u)
#define ZL_MAX_DEX_SIZE (128u * 1024u * 1024u)
#define ZL_MAX_DEX_COUNT 64

static inline bool ipc_read(int fd, void *buf, size_t len) {
    auto *p = static_cast<uint8_t *>(buf);
    while (len > 0) {
        ssize_t n = read(fd, p, len);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false; // error, timeout or peer closed
        p += n;
        len -= static_cast<size_t>(n);
    }
    return true;
}

static inline bool ipc_write(int fd, const void *buf, size_t len) {
    auto *p = static_cast<const uint8_t *>(buf);
    while (len > 0) {
        ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n;
        len -= static_cast<size_t>(n);
    }
    return true;
}

static inline bool ipc_read_u32(int fd, uint32_t *v) { return ipc_read(fd, v, sizeof(*v)); }

static inline bool ipc_write_u32(int fd, uint32_t v) { return ipc_write(fd, &v, sizeof(v)); }
