#include "adamz/backup/backup_mount_lifecycle_adapter.h"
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
        last_destination = destination;
        if (!succeed) return core::Result<std::uint32_t>::Failure(
            {core::ErrorCode::kIoFailure, "fixture recovery failure", "", false, false});
        return core::Result<std::uint32_t>::Success(0);
    }
    bool succeed{true};
    int calls{0};
    std::string last_destination;
};
class Archive final : public IBackupArchiveStore {
public:
    core::Result<std::string> Begin(const std::string&, const std::string&,
                                    std::uint64_t) override {
        return core::Result<std::string>::Success("txn:adapter");
    }
    core::Result<bool> WriteChunk(const std::string&, const std::string&,
                                  std::uint64_t, const std::vector<std::uint8_t>&) override {
        ++writes;
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> Commit(const std::string&,
                                     const BackupManifest&) override {
        return core::Result<std::string>::Success("backup:adapter");
    }
    core::Result<bool> Abort(const std::string&) override {
        ++aborts;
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
    int writes{0};
    int aborts{0};
};
class Resolver final : public IBackupMountDestinationResolver {
public:
    bool ResolveOpaqueDestination(const std::string& mount_point,
                                  std::string* destination) const override {
        if (mount_point != "/storage/usb" || destination == nullptr) return false;
        *destination = "storage:usb";
        return true;
    }
};
class Participant final : public IBackupDestinationLifecycleParticipant {
public:
    core::Result<std::uint32_t> OnDestinationMounted(
        const std::string& destination) override {
        ++mounts;
        last_destination = destination;
        if (!mount_succeeds) return core::Result<std::uint32_t>::Failure(
            {core::ErrorCode::kIoFailure, "fixture participant failure", "", false, false});
        return core::Result<std::uint32_t>::Success(0);
    }
    core::Result<bool> OnDestinationUnmounting(
        const std::string& destination) override {
        ++unmounts;
        last_destination = destination;
        return core::Result<bool>::Success(true);
    }
    bool mount_succeeds{true};
    int mounts{0};
    int unmounts{0};
    std::string last_destination;
};
}
int main() {
    Recovery recovery;
    BackupArchiveStartupRecovery gate(recovery);
    Archive archive;
    StartupGatedBackupArchiveStore gated(archive, gate);
    Resolver resolver;
    Participant participant;
    ConfiguredBackupMountDestinationResolver configured({
        {"/data/media", "backup:internal"},
        {"/storage/usb1", "backup:usb1"},
    });
    std::string configured_destination;
    Check(configured.valid() &&
          configured.ResolveOpaqueDestination("/storage/usb1", &configured_destination) &&
          configured_destination == "backup:usb1",
          "configured resolver maps exact allowlisted mount to opaque ID");
    Check(!configured.ResolveOpaqueDestination("/storage/usb2", &configured_destination),
          "configured resolver rejects unlisted mount points");
    ConfiguredBackupMountDestinationResolver duplicate({
        {"/storage/usb1", "backup:usb1"},
        {"/storage/usb1", "backup:usb2"},
    });
    Check(!duplicate.valid() &&
          !duplicate.ResolveOpaqueDestination("/storage/usb1", &configured_destination),
          "duplicate mount bindings invalidate the entire allowlist");
    ConfiguredBackupMountDestinationResolver unsafe({
        {"/storage/../data", "backup:internal"},
    });
    Check(!unsafe.valid(), "unsafe mount paths invalidate the allowlist");
    ConfiguredBackupMountDestinationResolver unsafe_reference({
        {"/storage/usb1", "../backup"},
    });
    Check(!unsafe_reference.valid(), "path-like destination IDs are rejected");
    {
        BackupMountLifecycleAdapter adapter(gated, resolver, &participant);
        Check(adapter.Register(), "runtime adapter registers");
        Check(adamz_backup_notify_mount_succeeded("/data") ==
              ADAMZ_BACKUP_MOUNT_NOT_HANDLED,
              "unconfigured mount points are ignored");
        Check(adamz_backup_notify_mount_succeeded("/storage/usb") ==
              ADAMZ_BACKUP_MOUNT_READY && gate.IsReady("storage:usb") &&
              recovery.calls == 1 && recovery.last_destination == "storage:usb" &&
              participant.mounts == 1 && participant.last_destination == "storage:usb",
              "successful mount recovers archive and all registered participants");
        auto begun = gated.Begin("storage:usb", "device", 1);
        Check(begun.ok(), "backup begins after mount recovery");
        Check(gated.WriteChunk(begun.value(), "boot", 0, {1}).ok(),
              "backup writes while mounted");
        Check(adamz_backup_notify_unmount_started("/storage/usb") ==
              ADAMZ_BACKUP_MOUNT_READY && !gate.IsReady("storage:usb") &&
              archive.aborts == 1 && participant.unmounts == 1 &&
              participant.last_destination == "storage:usb",
              "unmount invalidates archive and all registered participants");
        Check(!gated.WriteChunk(begun.value(), "boot", 1, {2}).ok() &&
              archive.writes == 1,
              "writes are blocked after unmount");
        Check(adamz_backup_notify_mount_succeeded("/storage/usb") ==
              ADAMZ_BACKUP_MOUNT_READY && gate.IsReady("storage:usb") &&
              recovery.calls == 2,
              "remount repeats startup recovery");
        recovery.succeed = false;
        Check(adamz_backup_notify_mount_succeeded("/storage/usb") ==
              ADAMZ_BACKUP_MOUNT_FAILED && !gate.IsReady("storage:usb"),
              "failed recovery leaves backup destination unavailable");
        Check(!gated.Begin("storage:usb", "device", 1).ok(),
              "backup creation remains blocked after failed recovery");
        recovery.succeed = true;
        participant.mount_succeeds = false;
        const int unmounts_before_rollback = participant.unmounts;
        Check(adamz_backup_notify_mount_succeeded("/storage/usb") ==
              ADAMZ_BACKUP_MOUNT_FAILED && !gate.IsReady("storage:usb") &&
              participant.unmounts == unmounts_before_rollback + 1,
              "partial participant recovery is rolled back and partition gate stays closed");
        participant.mount_succeeds = true;
        adapter.Unregister();
        Check(adamz_backup_notify_mount_succeeded("/storage/usb") ==
              ADAMZ_BACKUP_MOUNT_NOT_HANDLED,
              "unregister detaches runtime callbacks");
    }
    std::cout << "Backup mount lifecycle adapter tests passed\n";
    return 0;
}
