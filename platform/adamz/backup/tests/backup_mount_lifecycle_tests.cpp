#include "adamz/backup/backup_mount_lifecycle.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <thread>

namespace {
void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
struct Fixture {
    int mounts{0};
    int unmounts{0};
    int mount_result{1};
    int unmount_result{1};
    char last_mount[128]{};
};
int OnMount(void* opaque, const char* path) {
    auto* fixture = static_cast<Fixture*>(opaque);
    ++fixture->mounts;
    std::strncpy(fixture->last_mount, path, sizeof(fixture->last_mount) - 1);
    return fixture->mount_result;
}
int OnUnmount(void* opaque, const char* path) {
    auto* fixture = static_cast<Fixture*>(opaque);
    ++fixture->unmounts;
    std::strncpy(fixture->last_mount, path, sizeof(fixture->last_mount) - 1);
    return fixture->unmount_result;
}
}
struct BlockingFixture {
    std::mutex mutex;
    std::condition_variable condition;
    bool entered{false};
    bool release{false};
};
int BlockingMount(void* opaque, const char*) {
    auto* fixture = static_cast<BlockingFixture*>(opaque);
    std::unique_lock<std::mutex> lock(fixture->mutex);
    fixture->entered = true;
    fixture->condition.notify_all();
    fixture->condition.wait(lock, [&] { return fixture->release; });
    return 1;
}
int BlockingUnmount(void*, const char*) { return 1; }
int main() {
    Check(adamz_backup_notify_mount_succeeded("/data") ==
          ADAMZ_BACKUP_MOUNT_NOT_HANDLED &&
          adamz_backup_notify_mount_succeeded("relative") ==
          ADAMZ_BACKUP_MOUNT_NOT_HANDLED,
          "unregistered runtime leaves every ordinary TWRP mount unchanged");
    Fixture fixture;
    AdamzBackupMountLifecycleCallbacks callbacks{
        ADAMZ_BACKUP_MOUNT_LIFECYCLE_ABI, &fixture, OnMount, OnUnmount};
    Check(!adamz_backup_register_mount_lifecycle(nullptr),
          "null registration is rejected");
    auto invalid = callbacks;
    invalid.abi_version = 99;
    Check(!adamz_backup_register_mount_lifecycle(&invalid),
          "unknown ABI version is rejected");
    Check(adamz_backup_register_mount_lifecycle(&callbacks),
          "valid runtime registers");
    Check(!adamz_backup_register_mount_lifecycle(&callbacks),
          "second runtime cannot replace a live callback context");
    Check(adamz_backup_notify_mount_succeeded("/storage/usb") ==
          ADAMZ_BACKUP_MOUNT_READY && fixture.mounts == 1 &&
          std::strcmp(fixture.last_mount, "/storage/usb") == 0,
          "successful mount callback receives the TWRP mount point");
    fixture.mount_result = -1;
    Check(adamz_backup_notify_mount_succeeded("/storage/usb") ==
          ADAMZ_BACKUP_MOUNT_FAILED,
          "failed startup recovery is surfaced as backup-unavailable");
    Check(adamz_backup_notify_unmount_started("/storage/usb") ==
          ADAMZ_BACKUP_MOUNT_READY && fixture.unmounts == 1,
          "unmount callback runs before TWRP unmount");
    Check(adamz_backup_notify_mount_succeeded("relative") ==
          ADAMZ_BACKUP_MOUNT_FAILED,
          "non-absolute mount points are rejected");
    Check(adamz_backup_notify_mount_succeeded("/../storage") ==
          ADAMZ_BACKUP_MOUNT_FAILED,
          "parent traversal segments are rejected");
    Check(adamz_backup_notify_mount_succeeded("/storage//usb") ==
          ADAMZ_BACKUP_MOUNT_FAILED,
          "empty path segments are rejected");
    adamz_backup_unregister_mount_lifecycle(&fixture);
    Check(adamz_backup_notify_mount_succeeded("/storage/usb") ==
          ADAMZ_BACKUP_MOUNT_NOT_HANDLED,
          "unregister disables callbacks");
    std::cout << "Backup mount lifecycle bridge tests passed\n";
    return 0;
}
