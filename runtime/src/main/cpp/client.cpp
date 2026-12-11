#include "payload.hpp"

#include <string.h> // NOLINT(*-deprecated-headers)

int fetch_payload(int sock, const char *package_name, Payload *out) {
    size_t plen = strlen(package_name);
    if (plen == 0 || plen >= ZL_MAX_PACKAGE_LEN) return ZL_STATUS_ERROR;

    if (!ipc_write_u32(sock, ZL_REQ_MAGIC) ||
        !ipc_write_u32(sock, static_cast<uint32_t>(plen)) ||
        !ipc_write(sock, package_name, plen)) {
        return ZL_STATUS_ERROR;
    }

    uint32_t magic;
    uint32_t status;
    if (!ipc_read_u32(sock, &magic) || magic != ZL_RES_MAGIC) return ZL_STATUS_ERROR;
    if (!ipc_read_u32(sock, &status)) return ZL_STATUS_ERROR;
    if (status != ZL_STATUS_OK) {
        return status == ZL_STATUS_DISABLED ? ZL_STATUS_DISABLED : ZL_STATUS_ERROR;
    }

    uint32_t len;
    if (!ipc_read_u32(sock, &len) || len == 0 || len > ZL_MAX_DIR_LEN) return ZL_STATUS_ERROR;
    out->module_dir = static_cast<char *>(malloc(len + 1));
    if (out->module_dir == nullptr || !ipc_read(sock, out->module_dir, len)) return ZL_STATUS_ERROR;
    out->module_dir[len] = '\0';

    if (!ipc_read_u32(sock, &len) || len > ZL_MAX_PROPS_SIZE) return ZL_STATUS_ERROR;
    out->props = static_cast<uint8_t *>(malloc(len + 1));
    if (out->props == nullptr || !ipc_read(sock, out->props, len)) return ZL_STATUS_ERROR;
    out->props_len = len;

    uint32_t count;
    if (!ipc_read_u32(sock, &count) || count == 0 || count > ZL_MAX_DEX_COUNT) {
        return ZL_STATUS_ERROR;
    }
    for (uint32_t i = 0; i < count; i++) {
        uint32_t size;
        if (!ipc_read_u32(sock, &size) || size == 0 || size > ZL_MAX_DEX_SIZE) {
            return ZL_STATUS_ERROR;
        }
        void *data = malloc(size);
        if (data == nullptr) return ZL_STATUS_ERROR;
        // register before reading so ~Payload frees it on failure
        out->dex[i].data = data;
        out->dex[i].length = size;
        out->dex_count = i + 1;
        if (!ipc_read(sock, data, size)) return ZL_STATUS_ERROR;
    }
    return ZL_STATUS_OK;
}
