#include "adamz/backup/backup_mount_lifecycle_startup_coordinator.h"
#include "adamz/backup/backup_mount_lifecycle.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace adamz::backup;
namespace core = adamz::core;
namespace {
void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
class Recovery final : public IBackupArchiveStartupRecovery {
public:
    core::Result<std::uint32_t> RecoverStaleTransactions(
        const std::string& destination) override {
        ++calls;
        if (destination == fail_destination)
            return core::Result<std::uint32_t>::Failure(
                {core::ErrorCode::kIoFailure, "startup recovery failed", "", false, false});
        recovered.push_back(destination);
        return core::Result<std::uint32_t>::Success(0);
    }
    std::string fail_destination;
    int calls{0};
    std::vector<std::string> recovered;
};
class Archive final : public IBackupArchiveStore {
public:
    core::Result<std::string> Begin(const std::string&, const std::string&,
                                    std::uint64_t) override {
        return core::Result<std::string>::Success("txn:startup");
    }
    core::Result<bool> WriteChunk(const std::string&, const std::string&,
                                  std::uint64_t, const std::vector<std::uint8_t>&) override {
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> Commit(const std::string&,
                                     const BackupManifest&) override {
        return core::Result<std::string>::Success("backup:startup");
    }
    core::Result<bool> Abort(const std::string&) override {
        return core::Result<bool>::Success(true);
    }
    core::Result<BackupManifest> LoadManifest(const std::string&) override {
        return core::Result<BackupManifest>::Success({});
    }
    core::Result<std::vector<std::uint8_t>> ReadChunk(
        const std::string&, const std::string&, std::uint64_t,
        std::uint32_t) override {
        return core::Result<std::vector<std::uint8_t>>::Success({});
    }
};
}
int main() {
    Recovery recovery;
    BackupArchiveStartupRecovery gate(recovery);
    Archive archive;
    StartupGatedBackupArchiveStore store(archive, gate);
    ConfiguredBackupMountDestinationResolver resolver({
        {"/data/media", "backup:internal"},
        {"/storage/usb1", "backup:usb1"},
    });
    {
        BackupMountLifecycleStartupCoordinator startup(store, resolver);
        Check(!startup.ready(), "coordinator starts unavailable");
        Check(startup.Start({"/data/media", "/storage/usb1", "/system"}),
              "startup reconciles all mounted allowlisted destinations");
        Check(startup.ready() && recovery.calls == 2 &&
              gate.IsReady("backup:internal") && gate.IsReady("backup:usb1"),
              "ready is published only after every mounted destination recovers");
        Check(!startup.Start({"/data/media"} ) || recovery.calls == 2,
              "repeated start is idempotent");
        Check(startup.Stop(), "coordinator confirms callback and mount shutdown");
        Check(!startup.ready() &&
              adamz_backup_notify_mount_succeeded("/data/media") ==
                  ADAMZ_BACKUP_MOUNT_NOT_HANDLED,
              "stop unregisters lifecycle callbacks");
    }
    {
        Recovery twrp_recovery;
        BackupArchiveStartupRecovery twrp_gate(twrp_recovery);
        StartupGatedBackupArchiveStore twrp_store(archive, twrp_gate);
        BackupMountLifecycleStartupCoordinator twrp_startup(twrp_store, resolver);
        Check(twrp_startup.RegisterTwrpStartupHook(),
              "runtime registers TWRP startup callback");
        const char* mounted[] = {"/data/media", "/storage/usb1", "/system"};
        Check(adamz_backup_notify_recovery_startup(nullptr, 1) ==
                  ADAMZ_BACKUP_MOUNT_FAILED,
              "startup bridge rejects a null mount snapshot");
        const char* too_many_mounts[129]{};
        Check(adamz_backup_notify_recovery_startup(too_many_mounts, 129) ==
                  ADAMZ_BACKUP_MOUNT_FAILED,
              "startup bridge rejects an oversized mount snapshot");
        Check(adamz_backup_notify_recovery_startup(mounted, 3) ==
                  ADAMZ_BACKUP_MOUNT_READY,
              "TWRP startup notification reconciles its mounted partition snapshot");
        Check(twrp_startup.ready() && twrp_recovery.calls == 2,
              "TWRP startup callback completes recovery before readiness");
        Check(twrp_startup.Stop(), "TWRP startup hook fully detaches during Stop");
        Check(adamz_backup_notify_recovery_startup(mounted, 3) ==
                  ADAMZ_BACKUP_MOUNT_NOT_HANDLED,
              "stopping runtime unregisters TWRP startup callback");
    }
    Recovery failing_recovery;
    failing_recovery.fail_destination = "backup:usb1";
    BackupArchiveStartupRecovery failing_gate(failing_recovery);
    StartupGatedBackupArchiveStore failing_store(archive, failing_gate);
    BackupMountLifecycleStartupCoordinator failing_startup(failing_store, resolver);
    Check(!failing_startup.Start({"/data/media", "/storage/usb1"}) &&
          !failing_startup.ready(),
          "any mounted destination recovery failure prevents startup readiness");
    Check(adamz_backup_notify_mount_succeeded("/data/media") ==
              ADAMZ_BACKUP_MOUNT_NOT_HANDLED,
          "failed startup unregisters callbacks and fails closed");
    ConfiguredBackupMountDestinationResolver invalid({});
    BackupMountLifecycleStartupCoordinator invalid_startup(failing_store, invalid);
    Check(!invalid_startup.Start({}) && !invalid_startup.ready(),
          "invalid resolver configuration cannot start");
    std::cout << "Backup mount lifecycle startup coordinator tests passed\n";
    return 0;
}
