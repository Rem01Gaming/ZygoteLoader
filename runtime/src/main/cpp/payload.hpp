#pragma once

#include "ipc.hpp"

#include <stdlib.h> // NOLINT(*-deprecated-headers)

struct DexBlob {
    void *data = nullptr;
    uint32_t length = 0;
};

struct Payload {
    char *module_dir = nullptr; // NUL terminated
    uint8_t *props = nullptr;   // raw module.prop bytes
    uint32_t props_len = 0;
    DexBlob dex[ZL_MAX_DEX_COUNT];
    uint32_t dex_count = 0;

    Payload() = default;

    Payload(const Payload &) = delete;

    Payload &operator=(const Payload &) = delete;

    ~Payload() {
        free(module_dir);
        free(props);
        for (uint32_t i = 0; i < dex_count; i++) free(dex[i].data);
    }
};

int fetch_payload(int sock, const char *package_name, Payload *out);
