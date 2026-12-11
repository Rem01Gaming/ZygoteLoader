#include "main.hpp"

#include "logger.hpp"
#include "constants.hpp"
#include "dex.hpp"
#include "payload.hpp"
#include "raii.hpp"

#include <jni.h>

#include <string.h> // NOLINT(*-deprecated-headers)
#include <sys/stat.h>
#include <sys/time.h>

#define COMPANION_TIMEOUT_SEC 5

void ZygoteLoaderModule::onLoad(zygisk::Api *_api, JNIEnv *_env) {
    api = _api;
    env = _env;

    LOGD("Request dlclose module");
    api->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
}

const char *get_package_name(const char *data_dir, const char *process_name) {
    struct stat st; // NOLINT(*-pro-type-member-init)
    if (stat(data_dir, &st) == -1) {
        LOGD("skip injecting into %s - failed to stat data directory", process_name);
        return nullptr;
    }
    const char *last_slash = strrchr(data_dir, '/');
    const char *package_name;
    if (last_slash != nullptr) {
        package_name = last_slash + 1;
        LOGD("Package name: %s for process: %s", package_name, process_name);
    } else {
        LOGD("Failed to parse package name from app_data_dir: %s", data_dir);
        return nullptr;
    }
    return package_name;
}

void ZygoteLoaderModule::preAppSpecialize(zygisk::AppSpecializeArgs *args) {
    RAIIStr process_name = get_string_data(env, args->nice_name);
    RAIIStr data_dir = get_string_data(env, args->app_data_dir);

    if (!process_name || !data_dir) {
        LOGD("skip injecting into %d because its process_name or app_data_dir is null", args->uid);
        return;
    }

    const char *package_name = get_package_name(data_dir, process_name);
    if (!package_name) {
        return;
    }

    tryLoadDex(package_name, process_name);
    callJavaPreSpecialize();
}

void ZygoteLoaderModule::postAppSpecialize(const zygisk::AppSpecializeArgs *args) {
    callJavaPostSpecialize();
}

void ZygoteLoaderModule::preServerSpecialize(zygisk::ServerSpecializeArgs *args) {
    tryLoadDex(PACKAGE_SYSTEM_SERVER, PROCESS_SYSTEM_SERVER);
    callJavaPreSpecialize();
}

void ZygoteLoaderModule::postServerSpecialize(const zygisk::ServerSpecializeArgs *args) {
    callJavaPostSpecialize();
}

void ZygoteLoaderModule::tryLoadDex(const char *package_name, const char *process_name) {
    RAIIFD<true> sock = api->connectCompanion();
    if (!sock.isValid()) {
        LOGI("skip injecting into %s - companion is not available", package_name);
        return;
    }

    struct timeval tv = {COMPANION_TIMEOUT_SEC, 0};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    Payload payload;
    int status = fetch_payload(sock, package_name, &payload);
    if (status == ZL_STATUS_DISABLED) {
        return;
    }
    if (status != ZL_STATUS_OK) {
        LOGI("skip injecting into %s - companion request failed", package_name);
        return;
    }

    LOGD("Loading in %s", package_name);

    entrypoint = (jclass) env->NewGlobalRef(
            dex_load_and_init(env, package_name, process_name, &payload)
    );
}

void ZygoteLoaderModule::callJavaPreSpecialize() {
    if (entrypoint != nullptr) {
        call_pre_specialize(env, entrypoint);
    }
}

void ZygoteLoaderModule::callJavaPostSpecialize() {
    if (entrypoint != nullptr) {
        call_post_specialize(env, entrypoint);

        env->DeleteGlobalRef(entrypoint);
        entrypoint = nullptr;
    }
}

REGISTER_ZYGISK_MODULE(ZygoteLoaderModule)
