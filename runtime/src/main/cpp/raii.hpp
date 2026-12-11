#pragma once

#include "logger.hpp"

#include <unistd.h>

template<bool allow_invalid = false>
struct RAIIFD {
    RAIIFD(int fd) { // NOLINT(*-explicit-constructor)
        if (!allow_invalid) fatal_assert(fd != -1);
        value = fd;
    }

    ~RAIIFD() {
        if (isValid()) fatal_assert(close(value) >= 0);
    }

    bool isValid() const { // NOLINT(*-use-nodiscard)
        return value != -1;
    }

    operator int() const { // NOLINT(*-explicit-constructor)
        return value;
    }

    int value;
};

struct RAIIStr {
    RAIIStr(char *value) : value(value) { // NOLINT(*-explicit-constructor)
    }

    ~RAIIStr() {
        free(value);
    }

    operator char *() const { // NOLINT(*-explicit-constructor)
        return value;
    }

    char *value;
};
