#include "adamz/backup/backup_mount_lifecycle.h"

#include <cstddef>
#include <string.h>
#include <mutex>

namespace {
std::mutex g_callbacks_mutex;
AdamzBackupMountLifecycleCallbacks g_callbacks{};
bool g_registered = false;
std::mutex g_startup_mutex;
void* g_startup_context = nullptr;
AdamzBackupRecoveryStartupCallback g_startup_callback = nullptr;
std::mutex g_runtime_initializer_mutex;
void* g_runtime_initializer_context = nullptr;
AdamzBackupRuntimeInitializeCallback g_runtime_initializer = nullptr;

bool ValidMountPoint(const char* value) {
    if (value == nullptr || value[0] != '/') return false;
    const size_t length = ::strnlen(value, 513);
    if (length == 0 || length > 512) return false;
    if (length > 1 && value[length - 1] == '/') return false;
    for (size_t i = 0; i < length; ++i) {
        const unsigned char ch = static_cast<unsigned char>(value[i]);
        if (ch < 0x20 || ch == 0x7f) return false;
    }
    for (size_t start = 1; start < length;) {
        size_t end = start;
        while (end < length && value[end] != '/') ++end;
        const size_t segment_length = end - start;
        if (segment_length == 0 ||
            (segment_length == 1 && value[start] == '.') ||
            (segment_length == 2 && value[start] == '.' && value[start + 1] == '.')) {
            return false;
        }
        start = end + 1;
    }
    return true;
}

int Notify(const char* mount_point, bool is_mount) {
    std::lock_guard<std::mutex> lock(g_callbacks_mutex);
    if (!g_registered) return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
    if (!ValidMountPoint(mount_point)) return ADAMZ_BACKUP_MOUNT_FAILED;
    const AdamzBackupMountCallback callback = is_mount
        ? g_callbacks.on_mount_succeeded : g_callbacks.on_unmount_started;
    if (callback == nullptr) return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
    try {
        const int result = callback(g_callbacks.context, mount_point);
        if (result > 0) return ADAMZ_BACKUP_MOUNT_READY;
        if (result == 0) return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
        return ADAMZ_BACKUP_MOUNT_FAILED;
    } catch (...) {
        return ADAMZ_BACKUP_MOUNT_FAILED;
    }
}
}  // namespace

extern "C" int adamz_backup_register_mount_lifecycle(
    const AdamzBackupMountLifecycleCallbacks* callbacks) {
    if (callbacks == nullptr ||
        callbacks->abi_version != ADAMZ_BACKUP_MOUNT_LIFECYCLE_ABI ||
        callbacks->context == nullptr ||
        callbacks->on_mount_succeeded == nullptr ||
        callbacks->on_unmount_started == nullptr) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(g_callbacks_mutex);
    if (g_registered) return 0;
    g_callbacks = *callbacks;
    g_registered = true;
    return 1;
}

extern "C" void adamz_backup_unregister_mount_lifecycle(void* context) {
    std::lock_guard<std::mutex> lock(g_callbacks_mutex);
    if (g_registered && g_callbacks.context == context) {
        g_callbacks = {};
        g_registered = false;
    }
}

extern "C" int adamz_backup_notify_mount_succeeded(const char* mount_point) {
    return Notify(mount_point, true);
}

extern "C" int adamz_backup_notify_unmount_started(const char* mount_point) {
    return Notify(mount_point, false);
}

extern "C" int adamz_backup_register_recovery_startup(
    void* context, AdamzBackupRecoveryStartupCallback callback) {
    if (context == nullptr || callback == nullptr) return 0;
    std::lock_guard<std::mutex> lock(g_startup_mutex);
    if (g_startup_callback != nullptr) return 0;
    g_startup_context = context;
    g_startup_callback = callback;
    return 1;
}

extern "C" void adamz_backup_unregister_recovery_startup(void* context) {
    std::lock_guard<std::mutex> lock(g_startup_mutex);
    if (g_startup_context == context) {
        g_startup_context = nullptr;
        g_startup_callback = nullptr;
    }
}

extern "C" int adamz_backup_notify_recovery_startup(
    const char* const* mounted_mount_points, size_t count) {
    if ((mounted_mount_points == nullptr && count != 0) || count > 128)
        return ADAMZ_BACKUP_MOUNT_FAILED;
    std::lock_guard<std::mutex> lock(g_startup_mutex);
    if (g_startup_callback == nullptr) return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
    for (size_t i = 0; i < count; ++i) {
        if (!ValidMountPoint(mounted_mount_points[i]))
            return ADAMZ_BACKUP_MOUNT_FAILED;
    }
    try {
        return g_startup_callback(g_startup_context, mounted_mount_points, count);
    } catch (...) {
        return ADAMZ_BACKUP_MOUNT_FAILED;
    }
}

extern "C" int adamz_backup_register_runtime_initializer(
    void* context, AdamzBackupRuntimeInitializeCallback callback) {
    if (context == nullptr || callback == nullptr) return 0;
    std::lock_guard<std::mutex> lock(g_runtime_initializer_mutex);
    if (g_runtime_initializer != nullptr) return 0;
    g_runtime_initializer_context = context;
    g_runtime_initializer = callback;
    return 1;
}

extern "C" void adamz_backup_unregister_runtime_initializer(void* context) {
    std::lock_guard<std::mutex> lock(g_runtime_initializer_mutex);
    if (g_runtime_initializer_context == context) {
        g_runtime_initializer_context = nullptr;
        g_runtime_initializer = nullptr;
    }
}

extern "C" int adamz_backup_initialize_runtime() {
    std::lock_guard<std::mutex> lock(g_runtime_initializer_mutex);
    if (g_runtime_initializer == nullptr) return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
    try {
        const int result = g_runtime_initializer(g_runtime_initializer_context);
        if (result > 0) return ADAMZ_BACKUP_MOUNT_READY;
        if (result == 0) return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
        return ADAMZ_BACKUP_MOUNT_FAILED;
    } catch (...) {
        return ADAMZ_BACKUP_MOUNT_FAILED;
    }
}
