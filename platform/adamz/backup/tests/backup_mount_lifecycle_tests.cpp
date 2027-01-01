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
    bool self_unregister{false};
    int self_unregister_result{0};
};
int BlockingMount(void* opaque, const char* mount_point) {
    auto* fixture = static_cast<BlockingFixture*>(opaque);
    if (std::strcmp(mount_point, "/block") != 0) return 1;
    std::unique_lock<std::mutex> lock(fixture->mutex);
    fixture->entered = true;
    fixture->condition.notify_all();
    fixture->condition.wait(lock, [&] { return fixture->release; });
    lock.unlock();
    if (fixture->self_unregister)
        fixture->self_unregister_result =
            adamz_backup_unregister_mount_lifecycle(fixture);
    return 1;
}
int BlockingUnmount(void*, const char*) { return 1; }
int g_self_unregister_result = 0;
int SelfUnregisterMount(void* context, const char*) {
    g_self_unregister_result = adamz_backup_unregister_mount_lifecycle(context);
    return 1;
}
int SelfUnregisterUnmount(void*, const char*) { return 1; }
int g_self_startup_unregister_result = 0;
int SelfUnregisterStartup(void* context, const char* const*, size_t) {
    g_self_startup_unregister_result = adamz_backup_unregister_recovery_startup(context);
    return 1;
}
int g_self_runtime_unregister_result = 0;
int SelfUnregisterRuntime(void* context) {
    g_self_runtime_unregister_result = adamz_backup_unregister_runtime_initializer(context);
    return 1;
}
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
    int wrong_context = 0;
    Check(adamz_backup_unregister_mount_lifecycle(&wrong_context) == 0 &&
          adamz_backup_notify_mount_succeeded("/still-registered") ==
              ADAMZ_BACKUP_MOUNT_READY,
          "mismatched unregister is reported and cannot detach another owner");
    const int first_mount_status = adamz_backup_notify_mount_succeeded("/storage/usb");
    if (first_mount_status != ADAMZ_BACKUP_MOUNT_READY || fixture.mounts != 1 ||
        std::strcmp(fixture.last_mount, "/storage/usb") != 0) {
        std::cerr << "DEBUG mount bridge: status=" << first_mount_status
                  << " ready=" << ADAMZ_BACKUP_MOUNT_READY
                  << " callbacks=" << fixture.mounts
                  << " last_path=" << fixture.last_mount << '\\n';
    }
    Check(first_mount_status == ADAMZ_BACKUP_MOUNT_READY && fixture.mounts == 1 &&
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
    Check(adamz_backup_unregister_mount_lifecycle(&fixture) == 1,
          "external unregister confirms complete detachment");
    Check(adamz_backup_notify_mount_succeeded("/storage/usb") ==
          ADAMZ_BACKUP_MOUNT_NOT_HANDLED,
          "unregister disables callbacks");
    // A blocked callback must not hold the global callback registry lock:
    // another callback can enter, while unregister still waits for both leases.
    BlockingFixture blocking;
    AdamzBackupMountLifecycleCallbacks blocking_callbacks{
        ADAMZ_BACKUP_MOUNT_LIFECYCLE_ABI, &blocking,
        BlockingMount, BlockingUnmount};
    Check(adamz_backup_register_mount_lifecycle(&blocking_callbacks),
          "blocking callback fixture registers");
    int notify_result = ADAMZ_BACKUP_MOUNT_FAILED;
    std::thread notifier([&] {
        notify_result = adamz_backup_notify_mount_succeeded("/block");
    });
    {
        std::unique_lock<std::mutex> lock(blocking.mutex);
        blocking.condition.wait(lock, [&] { return blocking.entered; });
    }
    std::atomic<bool> concurrent_callback_finished{false};
    std::thread concurrent_notifier([&] {
        concurrent_callback_finished.store(
            adamz_backup_notify_mount_succeeded("/fast") == ADAMZ_BACKUP_MOUNT_READY);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    Check(concurrent_callback_finished.load(),
          "callback execution does not hold the global registry mutex");
    concurrent_notifier.join();

    std::atomic<bool> unregister_started{false};
    std::atomic<bool> unregister_finished{false};
    std::thread unregisterer([&] {
        unregister_started.store(true);
        adamz_backup_unregister_mount_lifecycle(&blocking);
        unregister_finished.store(true);
    });
    while (!unregister_started.load()) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    Check(!unregister_finished.load(),
          "unregister waits for an in-flight callback lease");
    {
        std::lock_guard<std::mutex> lock(blocking.mutex);
        blocking.release = true;
    }
    blocking.condition.notify_all();
    notifier.join();
    unregisterer.join();
    Check(notify_result == ADAMZ_BACKUP_MOUNT_READY &&
          unregister_finished.load() &&
          adamz_backup_notify_mount_succeeded("/fast") ==
              ADAMZ_BACKUP_MOUNT_NOT_HANDLED,
          "unregister returns only after callback completion and detaches context");
    // When self-unregistration races an external drain waiter, the slot must
    // not admit a replacement context until the external waiter has confirmed
    // that the old context is detached.
    BlockingFixture raced_self_unregister;
    raced_self_unregister.self_unregister = true;
    AdamzBackupMountLifecycleCallbacks raced_callbacks{
        ADAMZ_BACKUP_MOUNT_LIFECYCLE_ABI, &raced_self_unregister,
        BlockingMount, BlockingUnmount};
    Check(adamz_backup_register_mount_lifecycle(&raced_callbacks),
          "racing self-unregister fixture registers");
    std::thread raced_notifier([&] {
        adamz_backup_notify_mount_succeeded("/block");
    });
    {
        std::unique_lock<std::mutex> lock(raced_self_unregister.mutex);
        raced_self_unregister.condition.wait(lock, [&] { return raced_self_unregister.entered; });
    }
    std::atomic<int> raced_unregister_result{0};
    std::thread raced_unregisterer([&] {
        raced_unregister_result.store(
            adamz_backup_unregister_mount_lifecycle(&raced_self_unregister));
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    {
        std::lock_guard<std::mutex> lock(raced_self_unregister.mutex);
        raced_self_unregister.release = true;
    }
    raced_self_unregister.condition.notify_all();
    raced_notifier.join();
    raced_unregisterer.join();
    Check(raced_self_unregister.self_unregister_result == 2 &&
          raced_unregister_result.load() == 1,
          "external unregister confirms detachment after concurrent self-unregister");
    Fixture replacement_fixture;
    AdamzBackupMountLifecycleCallbacks replacement_callbacks{
        ADAMZ_BACKUP_MOUNT_LIFECYCLE_ABI, &replacement_fixture, OnMount, OnUnmount};
    Check(adamz_backup_register_mount_lifecycle(&replacement_callbacks) &&
          adamz_backup_unregister_mount_lifecycle(&replacement_fixture) == 1,
          "replacement context registers only after every unregister waiter drains");

    int self_unregister_context = 0;
    AdamzBackupMountLifecycleCallbacks self_unregister_callbacks{
        ADAMZ_BACKUP_MOUNT_LIFECYCLE_ABI, &self_unregister_context,
        SelfUnregisterMount, SelfUnregisterUnmount};
    Check(adamz_backup_register_mount_lifecycle(&self_unregister_callbacks),
          "self-unregister callback fixture registers");
    Check(adamz_backup_notify_mount_succeeded("/self-unregister") ==
              ADAMZ_BACKUP_MOUNT_READY && g_self_unregister_result == 2 &&
          adamz_backup_notify_mount_succeeded("/after-self-unregister") ==
              ADAMZ_BACKUP_MOUNT_NOT_HANDLED,
          "callback can unregister itself without deadlock and detaches after lease release");

    int self_unregister_startup_context = 0;
    Check(adamz_backup_register_recovery_startup(
              &self_unregister_startup_context, SelfUnregisterStartup),
          "startup self-unregister callback fixture registers");
    const char* startup_mounts[] = {"/data"};
    Check(adamz_backup_notify_recovery_startup(startup_mounts, 1) ==
              ADAMZ_BACKUP_MOUNT_READY && g_self_startup_unregister_result == 2 &&
          adamz_backup_notify_recovery_startup(startup_mounts, 1) ==
              ADAMZ_BACKUP_MOUNT_NOT_HANDLED,
          "startup callback can unregister itself without deadlock and detaches after lease release");

    int self_unregister_runtime_context = 0;
    Check(adamz_backup_register_runtime_initializer(
              &self_unregister_runtime_context, SelfUnregisterRuntime),
          "runtime initializer self-unregister fixture registers");
    Check(adamz_backup_initialize_runtime() == ADAMZ_BACKUP_MOUNT_READY &&
          g_self_runtime_unregister_result == 2 &&
          adamz_backup_initialize_runtime() == ADAMZ_BACKUP_MOUNT_NOT_HANDLED,
          "runtime initializer self-unregister is deferred until its callback lease returns");
    std::cout << "Backup mount lifecycle bridge tests passed\n";
    return 0;
}
