#include "ext/zygisk.hpp"
#include "constants.hpp"
#include "ipc.hpp"
#include "logger.hpp"

#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h> // NOLINT(*-deprecated-headers)
#include <string.h> // NOLINT(*-deprecated-headers)
#include <sys/stat.h>

#define ZL_ID_CAPACITY 64
#ifndef ZL_DEFAULT_ID
#define ZL_DEFAULT_ID ""
#endif

struct ModuleIdSlot {
    char magic[16];
    char id[ZL_ID_CAPACITY];
};

[[gnu::used]] static volatile ModuleIdSlot g_module_id_slot = {
        {'Z', 'L', '_', 'M', 'O', 'D', '_', 'I', 'D', '_', 'S', 'L', 'O', 'T', '!', '1'},
        ZL_DEFAULT_ID
};

static char g_module_dir[ZL_MAX_DIR_LEN];
static pthread_once_t g_resolve_once = PTHREAD_ONCE_INIT;

static bool is_dir(const char *path) {
    struct stat st; // NOLINT(*-pro-type-member-init)
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool valid_id(const char *id) {
    if (id[0] == '\0' || strcmp(id, ".") == 0 || strcmp(id, "..") == 0) return false;
    return strchr(id, '/') == nullptr;
}

static void resolve_module_dir() {
    g_module_dir[0] = '\0';

    char id[ZL_ID_CAPACITY + 1];
    for (int i = 0; i < ZL_ID_CAPACITY; i++) id[i] = g_module_id_slot.id[i];
    id[ZL_ID_CAPACITY] = '\0';
    if (valid_id(id)) {
        char path[ZL_MAX_DIR_LEN];
        snprintf(path, sizeof(path), "%s/%s", ZL_MODULES_ROOT, id);
        if (is_dir(path)) {
            strcpy(g_module_dir, path);
            return;
        }
        LOGI("module dir %s does not exist", path);
    }

    LOGI("unable to resolve module directory (id slot not patched?)");
}

static bool read_whole_file(int dirfd, const char *name, uint32_t max_size,
                            uint8_t **out, uint32_t *out_len) {
    int fd = openat(dirfd, name, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;

    struct stat st; // NOLINT(*-pro-type-member-init)
    if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
        static_cast<uint64_t>(st.st_size) > max_size) {
        close(fd);
        return false;
    }

    auto size = static_cast<uint32_t>(st.st_size);
    auto *buf = static_cast<uint8_t *>(malloc(size));
    bool ok = buf != nullptr && ipc_read(fd, buf, size);
    close(fd);
    if (!ok) {
        free(buf);
        return false;
    }
    *out = buf;
    *out_len = size;
    return true;
}

static bool test_package(int packages_dir, const char *name) {
    return faccessat(packages_dir, name, F_OK, 0) == 0;
}

static bool should_enable(int module_dir, const char *package_name) {
    int packages_dir = openat(module_dir, "packages", O_PATH | O_DIRECTORY | O_CLOEXEC);
    if (packages_dir < 0) return false;
    bool enabled = test_package(packages_dir, package_name) ^ test_package(packages_dir, ALL_PACKAGES);
    close(packages_dir);
    return enabled;
}

struct DexName {
    char name[64];
    int index;
};

static int dex_index(const char *name) {
    const char *p = name + 7; // after "classes"
    if (strcmp(p, ".dex") == 0) return 1;
    char *end = nullptr;
    long v = strtol(p, &end, 10);
    if (end != p && strcmp(end, ".dex") == 0 && v > 0 && v < 100000) return static_cast<int>(v);
    return 0x7fffffff;
}

static bool dex_less(const DexName &a, const DexName &b) {
    if (a.index != b.index) return a.index < b.index;
    return strcmp(a.name, b.name) < 0;
}

static int list_dex(int module_dir, DexName *out, int max) {
    int dup_fd = fcntl(module_dir, F_DUPFD_CLOEXEC, 0);
    if (dup_fd < 0) return -1;
    DIR *dir = fdopendir(dup_fd);
    if (dir == nullptr) {
        close(dup_fd);
        return -1;
    }

    int count = 0;
    struct dirent64 *entry;
    while ((entry = readdir64(dir)) != nullptr) {
        const char *name = entry->d_name;
        if (strncmp(name, "classes", 7) != 0 || strstr(name, ".dex") == nullptr) continue;
        if (strlen(name) >= sizeof(out[0].name)) continue;
        if (entry->d_type != DT_REG && entry->d_type != DT_UNKNOWN) continue;
        if (count == max) break;
        strcpy(out[count].name, name);
        out[count].index = dex_index(name);
        count++;
    }
    closedir(dir); // also closes dup_fd

    for (int i = 1; i < count; i++) { // insertion sort
        DexName key = out[i];
        int j = i - 1;
        while (j >= 0 && dex_less(key, out[j])) {
            out[j + 1] = out[j];
            j--;
        }
        out[j + 1] = key;
    }
    return count;
}

static void reply_status(int client, uint32_t status) {
    ipc_write_u32(client, ZL_RES_MAGIC);
    ipc_write_u32(client, status);
}

static void companion_handler(int client) {
    uint32_t magic;
    uint32_t len;
    if (!ipc_read_u32(client, &magic) || magic != ZL_REQ_MAGIC) return;
    if (!ipc_read_u32(client, &len) || len == 0 || len >= ZL_MAX_PACKAGE_LEN) return;

    char package_name[ZL_MAX_PACKAGE_LEN];
    if (!ipc_read(client, package_name, len)) return;
    package_name[len] = '\0';
    // used as a file name below
    if (strchr(package_name, '/') != nullptr || strcmp(package_name, "..") == 0) {
        reply_status(client, ZL_STATUS_ERROR);
        return;
    }

    pthread_once(&g_resolve_once, resolve_module_dir);
    if (g_module_dir[0] == '\0') {
        reply_status(client, ZL_STATUS_ERROR);
        return;
    }

    int module_dir = open(g_module_dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (module_dir < 0) {
        LOGI("open %s failed: %s", g_module_dir, strerror(errno));
        reply_status(client, ZL_STATUS_ERROR);
        return;
    }

    if (!should_enable(module_dir, package_name)) {
        close(module_dir);
        reply_status(client, ZL_STATUS_DISABLED);
        return;
    }

    DexName names[ZL_MAX_DEX_COUNT];
    int dex_count = list_dex(module_dir, names, ZL_MAX_DEX_COUNT);

    uint8_t *props = nullptr;
    uint32_t props_len = 0;
    uint8_t *dex[ZL_MAX_DEX_COUNT] = {};
    uint32_t dex_len[ZL_MAX_DEX_COUNT] = {};
    bool ok = dex_count > 0 &&
              read_whole_file(module_dir, "module.prop", ZL_MAX_PROPS_SIZE, &props, &props_len);
    for (int i = 0; ok && i < dex_count; i++) {
        ok = read_whole_file(module_dir, names[i].name, ZL_MAX_DEX_SIZE, &dex[i], &dex_len[i]);
        if (!ok) LOGI("failed to read %s/%s", g_module_dir, names[i].name);
    }
    close(module_dir);

    if (ok) {
        auto dir_len = static_cast<uint32_t>(strlen(g_module_dir));
        ok = ipc_write_u32(client, ZL_RES_MAGIC) &&
             ipc_write_u32(client, ZL_STATUS_OK) &&
             ipc_write_u32(client, dir_len) && ipc_write(client, g_module_dir, dir_len) &&
             ipc_write_u32(client, props_len) && ipc_write(client, props, props_len) &&
             ipc_write_u32(client, static_cast<uint32_t>(dex_count));
        for (int i = 0; ok && i < dex_count; i++) {
            ok = ipc_write_u32(client, dex_len[i]) && ipc_write(client, dex[i], dex_len[i]);
        }
    } else {
        reply_status(client, ZL_STATUS_ERROR);
    }

    free(props);
    for (int i = 0; i < ZL_MAX_DEX_COUNT; i++) free(dex[i]);
}

REGISTER_ZYGISK_COMPANION(companion_handler)
