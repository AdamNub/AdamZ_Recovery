#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ADAMZ_BACKUP_MOUNT_LIFECYCLE_ABI 1u

enum {
    ADAMZ_BACKUP_MOUNT_NOT_HANDLED = 0,
    ADAMZ_BACKUP_MOUNT_READY = 1,
    ADAMZ_BACKUP_MOUNT_FAILED = -1,
};

typedef int (*AdamzBackupMountCallback)(void* context, const char* mount_point);
typedef int (*AdamzBackupRecoveryStartupCallback)(
    void* context, const char* const* mounted_mount_points, size_t count);
typedef int (*AdamzBackupRuntimeInitializeCallback)(void* context);

typedef struct AdamzBackupMountLifecycleCallbacks {
    uint32_t abi_version;
    void* context;
    AdamzBackupMountCallback on_mount_succeeded;
    AdamzBackupMountCallback on_unmount_started;
} AdamzBackupMountLifecycleCallbacks;

// Exactly one runtime may register. Callbacks receive TWRP mount points only;
// they must map configured destinations to opaque references before touching
// the archive store. Return NOT_HANDLED for unrelated mount points, READY when
// the lifecycle action completed, and FAILED to keep backup access disabled.
// A callback may unregister its own context; detachment is deferred until
// its callback lease is released. External unregister waits for all in-flight
// callbacks to finish. Registering a replacement from inside a callback is not
// supported; register only after the previous unregister has completed.
int adamz_backup_register_mount_lifecycle(
    const AdamzBackupMountLifecycleCallbacks* callbacks);
// Returns 1 when detached (or already absent), 2 when self-detachment is
// deferred until the callback lease returns, and 0 when detachment fails.
int adamz_backup_unregister_mount_lifecycle(void* context);

// Optional startup hook installed by the production recovery runtime. TWRP calls
// notify once after fstab partitions are initialized and before exposing actions.
int adamz_backup_register_recovery_startup(
    void* context, AdamzBackupRecoveryStartupCallback callback);
// Uses the same 1/2/0 detachment result as mount lifecycle unregister.
int adamz_backup_unregister_recovery_startup(void* context);
int adamz_backup_notify_recovery_startup(
    const char* const* mounted_mount_points, size_t count);

// Optional device-runtime bootstrap. TWRP calls initialize before fstab setup;
// no registered initializer means backup remains unavailable.
int adamz_backup_register_runtime_initializer(
    void* context, AdamzBackupRuntimeInitializeCallback callback);
// Uses the same 1/2/0 detachment result as mount lifecycle unregister.
int adamz_backup_unregister_runtime_initializer(void* context);
int adamz_backup_initialize_runtime();

// Safe to call when no runtime is registered; returns NOT_HANDLED.
int adamz_backup_notify_mount_succeeded(const char* mount_point);
int adamz_backup_notify_unmount_started(const char* mount_point);

#ifdef __cplusplus
}
#endif
