#include "adamz/backup/backup_mount_lifecycle.h"

#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <mutex>

namespace {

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

// Track callback execution per thread so unregister invoked recursively
// from a callback can defer final detachment instead of waiting on itself.
struct CallbackExecutionFrame {
    const void* slot;
    CallbackExecutionFrame* previous;
};
thread_local CallbackExecutionFrame* g_callback_execution = nullptr;

class CallbackExecutionScope final {
public:
    explicit CallbackExecutionScope(const void* slot)
        : frame_{slot, g_callback_execution} {
        g_callback_execution = &frame_;
    }
    ~CallbackExecutionScope() { g_callback_execution = frame_.previous; }
    CallbackExecutionScope(const CallbackExecutionScope&) = delete;
    CallbackExecutionScope& operator=(const CallbackExecutionScope&) = delete;
private:
    CallbackExecutionFrame frame_;
};

bool IsExecutingCallbackFor(const void* slot) {
    for (auto* frame = g_callback_execution; frame != nullptr;
         frame = frame->previous) {
        if (frame->slot == slot) return true;
    }
    return false;
}

// A callback lease pins its context until the callback returns. No registry
// mutex is held while external recovery code executes.
template <typename Callbacks>
class CallbackSlot final {
public:
    struct Snapshot {
        void* context{nullptr};
        Callbacks callbacks{};
    };

    bool Register(void* context, const Callbacks& callbacks) {
        if (context == nullptr) return false;
        std::lock_guard<std::mutex> lock(mutex_);
        if (context_ != nullptr || closing_) return false;
        context_ = context;
        callbacks_ = callbacks;
        return true;
    }

    bool Acquire(Snapshot* snapshot) {
        if (snapshot == nullptr) return false;
        std::lock_guard<std::mutex> lock(mutex_);
        if (context_ == nullptr || closing_) return false;
        ++active_;
        snapshot->context = context_;
        snapshot->callbacks = callbacks_;
        return true;
    }

    void Release() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (active_ != 0) --active_;
        if (active_ == 0) {
            if (unregister_pending_) {
                context_ = nullptr;
                callbacks_ = {};
                unregister_pending_ = false;
                if (unregister_waiters_ == 0) closing_ = false;
            }
            drained_.notify_all();
        }
    }

    // 1 = detached, 2 = deferred until this callback lease returns, 0 = failure.
    int Unregister(void* context) {
        std::unique_lock<std::mutex> lock(mutex_);
        if (context_ == nullptr) return 1;
        if (context_ != context) return 0;
        closing_ = true;
        if (IsExecutingCallbackFor(this)) {
            // This callback owns one of active_'s leases. Defer clearing the
            // context until Release() observes that every callback has exited.
            unregister_pending_ = true;
            return 2;
        }
        ++unregister_waiters_;
        try {
            drained_.wait(lock, [this] { return active_ == 0; });
        } catch (...) {
            --unregister_waiters_;
            if (unregister_waiters_ == 0 && context_ == nullptr) closing_ = false;
            drained_.notify_all();
            throw;
        }
        // Keep registration closed until every concurrent unregister caller
        // has observed the same drained state; otherwise a replacement context
        // could register before an older waiter confirms detachment.
        if (context_ == context) {
            context_ = nullptr;
            callbacks_ = {};
        }
        unregister_pending_ = false;
        --unregister_waiters_;
        if (unregister_waiters_ == 0 && context_ == nullptr) closing_ = false;
        drained_.notify_all();
        return context_ == nullptr ? 1 : 0;
    }

private:
    std::mutex mutex_;
    std::condition_variable drained_;
    void* context_{nullptr};
    Callbacks callbacks_{};
    size_t active_{0};
    bool closing_{false};
    bool unregister_pending_{false};
    size_t unregister_waiters_{0};
};

struct StartupCallbacks {
    AdamzBackupRecoveryStartupCallback callback{nullptr};
};
struct RuntimeCallbacks {
    AdamzBackupRuntimeInitializeCallback callback{nullptr};
};

CallbackSlot<AdamzBackupMountLifecycleCallbacks> g_mount_slot;
CallbackSlot<StartupCallbacks> g_startup_slot;
CallbackSlot<RuntimeCallbacks> g_runtime_slot;

template <typename Slot>
class CallbackRelease final {
public:
    explicit CallbackRelease(Slot& slot) : slot_(slot) {}
    ~CallbackRelease() {
        try { slot_.Release(); } catch (...) {}
    }
    CallbackRelease(const CallbackRelease&) = delete;
    CallbackRelease& operator=(const CallbackRelease&) = delete;
private:
    Slot& slot_;
};

int NormalizeCallbackResult(int result) {
    if (result > 0) return ADAMZ_BACKUP_MOUNT_READY;
    if (result == 0) return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
    return ADAMZ_BACKUP_MOUNT_FAILED;
}

int Notify(const char* mount_point, bool is_mount) {
    CallbackSlot<AdamzBackupMountLifecycleCallbacks>::Snapshot snapshot;
    if (!g_mount_slot.Acquire(&snapshot)) return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
    CallbackRelease release(g_mount_slot);
    if (!ValidMountPoint(mount_point)) return ADAMZ_BACKUP_MOUNT_FAILED;
    const auto callback = is_mount ? snapshot.callbacks.on_mount_succeeded
                                   : snapshot.callbacks.on_unmount_started;
    if (callback == nullptr) return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
    CallbackExecutionScope execution(&g_mount_slot);
    try {
        return NormalizeCallbackResult(callback(snapshot.context, mount_point));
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
        callbacks->on_unmount_started == nullptr) return 0;
    try {
        return g_mount_slot.Register(callbacks->context, *callbacks) ? 1 : 0;
    } catch (...) { return 0; }
}

extern "C" int adamz_backup_unregister_mount_lifecycle(void* context) {
    try { return g_mount_slot.Unregister(context); } catch (...) { return 0; }
}

extern "C" int adamz_backup_notify_mount_succeeded(const char* mount_point) {
    try { return Notify(mount_point, true); }
    catch (...) { return ADAMZ_BACKUP_MOUNT_FAILED; }
}

extern "C" int adamz_backup_notify_unmount_started(const char* mount_point) {
    try { return Notify(mount_point, false); }
    catch (...) { return ADAMZ_BACKUP_MOUNT_FAILED; }
}

extern "C" int adamz_backup_register_recovery_startup(
    void* context, AdamzBackupRecoveryStartupCallback callback) {
    if (context == nullptr || callback == nullptr) return 0;
    try {
        return g_startup_slot.Register(context, StartupCallbacks{callback}) ? 1 : 0;
    } catch (...) { return 0; }
}

extern "C" int adamz_backup_unregister_recovery_startup(void* context) {
    try { return g_startup_slot.Unregister(context); } catch (...) { return 0; }
}

extern "C" int adamz_backup_notify_recovery_startup(
    const char* const* mounted_mount_points, size_t count) {
    if ((mounted_mount_points == nullptr && count != 0) || count > 128)
        return ADAMZ_BACKUP_MOUNT_FAILED;
    try {
        CallbackSlot<StartupCallbacks>::Snapshot snapshot;
        if (!g_startup_slot.Acquire(&snapshot)) return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
        CallbackRelease release(g_startup_slot);
        for (size_t i = 0; i < count; ++i) {
            if (!ValidMountPoint(mounted_mount_points[i]))
                return ADAMZ_BACKUP_MOUNT_FAILED;
        }
        CallbackExecutionScope execution(&g_startup_slot);
        try {
            return NormalizeCallbackResult(
                snapshot.callbacks.callback(snapshot.context, mounted_mount_points, count));
        } catch (...) {
            return ADAMZ_BACKUP_MOUNT_FAILED;
        }
    } catch (...) {
        return ADAMZ_BACKUP_MOUNT_FAILED;
    }
}

extern "C" int adamz_backup_register_runtime_initializer(
    void* context, AdamzBackupRuntimeInitializeCallback callback) {
    if (context == nullptr || callback == nullptr) return 0;
    try {
        return g_runtime_slot.Register(context, RuntimeCallbacks{callback}) ? 1 : 0;
    } catch (...) { return 0; }
}

extern "C" int adamz_backup_unregister_runtime_initializer(void* context) {
    try { return g_runtime_slot.Unregister(context); } catch (...) { return 0; }
}

extern "C" int adamz_backup_initialize_runtime() {
    try {
        CallbackSlot<RuntimeCallbacks>::Snapshot snapshot;
        if (!g_runtime_slot.Acquire(&snapshot)) return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
        CallbackRelease release(g_runtime_slot);
        CallbackExecutionScope execution(&g_runtime_slot);
        try {
            return NormalizeCallbackResult(
                snapshot.callbacks.callback(snapshot.context));
        } catch (...) {
            return ADAMZ_BACKUP_MOUNT_FAILED;
        }
    } catch (...) {
        return ADAMZ_BACKUP_MOUNT_FAILED;
    }
}
