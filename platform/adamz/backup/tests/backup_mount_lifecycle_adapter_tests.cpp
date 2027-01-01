#include "adamz/backup/backup_mount_lifecycle_adapter.h"
#include "adamz/backup/backup_mount_lifecycle.h"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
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
        if (throw_on_recover) throw std::runtime_error("fixture recovery exception");
        if (!succeed) return core::Result<std::uint32_t>::Failure(
            {core::ErrorCode::kIoFailure, "fixture recovery failure", "", false, false});
        return core::Result<std::uint32_t>::Success(0);
    }
    bool succeed{true};
    bool throw_on_recover{false};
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
        if (fail_aborts) return core::Result<bool>::Failure(
            {core::ErrorCode::kIoFailure, "fixture abort failure", "", false, true});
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
    bool fail_aborts{false};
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
class RegistrationLifecycle final : public IBackupMountRegistrationLifecycle {
public:
    core::Result<std::string> RegisterVerifiedMount(const std::string& mount) override {
        ++registers;
        if (throw_on_register) throw std::runtime_error("fixture registration exception");
        if (mount != "/verified/usb") return core::Result<std::string>::Failure(
            {core::ErrorCode::kTargetNotFound, "not managed", "", false, false});
        registered = true;
        return core::Result<std::string>::Success(returned_destination);
    }
    core::Result<bool> PrepareUnmount(
        const std::string& mount, std::string* destination) override {
        ++prepares;
        if (mount != "/verified/usb" || destination == nullptr)
            return core::Result<bool>::Failure(
                {core::ErrorCode::kInvalidArgument, "bad mount", "", false, false});
        // The injected exception is thrown before this fixture acquires a
        // registration. Report that no resource exists to roll back.
        if (!registered) return core::Result<bool>::Success(false);
        *destination = returned_destination;
        if (!quiesce) return core::Result<bool>::Failure(
            {core::ErrorCode::kPreconditionFailed, "operations still active", "", false, false});
        return core::Result<bool>::Success(true);
    }
    core::Result<bool> QuiesceMount(
        const std::string&, const std::string& destination) override {
        ++broker_quiesces;
        if (!broker_quiesce) return core::Result<bool>::Failure(
            {core::ErrorCode::kPreconditionFailed, "broker still has open handles", "", false, false});
        return core::Result<bool>::Success(destination == returned_destination);
    }
    core::Result<bool> ReleaseMount(
        const std::string&, const std::string& destination) override {
        ++releases;
        const bool valid = destination == returned_destination;
        if (valid) registered = false;
        return core::Result<bool>::Success(valid);
    }
    bool quiesce{false};
    bool broker_quiesce{false};
    bool throw_on_register{false};
    bool registered{false};
    std::string returned_destination{"trusted:usb:g7"};
    int registers{0};
    int prepares{0};
    int broker_quiesces{0};
    int releases{0};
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
        const int resolver_mount_status = adamz_backup_notify_mount_succeeded("/storage/usb");
        if (resolver_mount_status != ADAMZ_BACKUP_MOUNT_READY || !gate.IsReady("storage:usb") ||
            recovery.calls != 1 || recovery.last_destination != "storage:usb" ||
            participant.mounts != 1 || participant.last_destination != "storage:usb") {
            std::cerr << "DEBUG resolver mount: status=" << resolver_mount_status
                      << " ready=" << gate.IsReady("storage:usb")
                      << " recoveries=" << recovery.calls
                      << " destination=" << recovery.last_destination
                      << " participant_mounts=" << participant.mounts
                      << " participant_destination=" << participant.last_destination << '\\n';
        }
        Check(resolver_mount_status == ADAMZ_BACKUP_MOUNT_READY && gate.IsReady("storage:usb") &&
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
        auto retry_transaction = gated.Begin("storage:usb", "device", 2);
        Check(retry_transaction.ok() &&
              gated.WriteChunk(retry_transaction.value(), "boot", 0, {3}).ok(),
              "retry fixture starts a live transaction");
        const int participant_unmounts_before_retry = participant.unmounts;
        archive.fail_aborts = true;
        Check(adamz_backup_notify_unmount_started("/storage/usb") ==
                  ADAMZ_BACKUP_MOUNT_FAILED &&
              participant.unmounts == participant_unmounts_before_retry + 1,
              "failed archive abort retains the completed participant teardown stage");
        archive.fail_aborts = false;
        Check(adamz_backup_notify_unmount_started("/storage/usb") ==
                  ADAMZ_BACKUP_MOUNT_READY &&
              participant.unmounts == participant_unmounts_before_retry + 1,
              "retry completes archive teardown without invoking participant teardown twice");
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
    // Production registration path: destinations come only from a
    // verified-mount registrar, and failed quiescence blocks TWRP unmount.
    Recovery trusted_recovery;
    BackupArchiveStartupRecovery trusted_gate(trusted_recovery);
    Archive trusted_archive;
    StartupGatedBackupArchiveStore trusted_store(trusted_archive, trusted_gate);
    Resolver unused_resolver;
    RegistrationLifecycle registration;
    {
        BackupMountLifecycleAdapter trusted_adapter(
            trusted_store, unused_resolver, nullptr, &registration);
        Check(trusted_adapter.Register(), "verified mount adapter registers");
        registration.throw_on_register = true;
        Check(adamz_backup_notify_mount_succeeded("/verified/usb") ==
                  ADAMZ_BACKUP_MOUNT_FAILED,
              "exceptions from mount providers are contained at the C callback boundary");
        registration.throw_on_register = false;
        Check(adamz_backup_notify_mount_succeeded("/unlisted/path") ==
                  ADAMZ_BACKUP_MOUNT_NOT_HANDLED,
              "verified source may decline unrelated mount points");
        const int trusted_mount_status = adamz_backup_notify_mount_succeeded("/verified/usb");
        if (trusted_mount_status != ADAMZ_BACKUP_MOUNT_READY ||
            !trusted_gate.IsReady("trusted:usb:g7")) {
            std::cerr << "DEBUG trusted mount: status=" << trusted_mount_status
                      << " ready=" << trusted_gate.IsReady("trusted:usb:g7")
                      << " recoveries=" << trusted_recovery.calls
                      << " destination=" << trusted_recovery.last_destination
                      << " releases=" << registration.releases << '\\n';
        }
        Check(trusted_mount_status == ADAMZ_BACKUP_MOUNT_READY &&
              trusted_gate.IsReady("trusted:usb:g7"),
              "verified registration supplies the generation-bound destination");
        Check(adamz_backup_notify_unmount_started("/verified/usb") ==
                  ADAMZ_BACKUP_MOUNT_FAILED &&
              !trusted_gate.IsReady("trusted:usb:g7") &&
              registration.releases == 0,
              "failed quiescence invalidates backup admission and refuses release");
        registration.quiesce = true;
        Check(adamz_backup_notify_unmount_started("/verified/usb") ==
                  ADAMZ_BACKUP_MOUNT_FAILED &&
              registration.releases == 0,
              "broker drain failure keeps the verified registration pinned");
        registration.broker_quiesce = true;
        Check(adamz_backup_notify_unmount_started("/verified/usb") ==
                  ADAMZ_BACKUP_MOUNT_READY &&
              registration.releases == 1,
              "archive cleanup precedes broker drain and final mount release");
        Check(adamz_backup_notify_mount_succeeded("/verified/usb") ==
                  ADAMZ_BACKUP_MOUNT_READY,
              "verified mount can be admitted again as a new lifecycle event");
        registration.quiesce = false;
        Check(!trusted_adapter.Shutdown() && registration.releases == 1 &&
              adamz_backup_notify_mount_succeeded("/verified/usb") ==
                  ADAMZ_BACKUP_MOUNT_FAILED,
              "shutdown reports a failed source drain and keeps mount guards installed");
        registration.quiesce = true;
        registration.broker_quiesce = false;
        Check(!trusted_adapter.Shutdown() && registration.releases == 1,
              "shutdown reports a failed broker drain and retains the registration");
        registration.broker_quiesce = true;
        Check(trusted_adapter.Shutdown() && registration.releases == 2 &&
              adamz_backup_notify_mount_succeeded("/verified/usb") ==
                  ADAMZ_BACKUP_MOUNT_NOT_HANDLED,
              "shutdown unregisters callbacks only after every verified mount is released");
    }

    // A provider exception after successful registration must not strand an
    // untracked broker registration. The failed mount remains rollbackable.
    Recovery throwing_recovery;
    BackupArchiveStartupRecovery throwing_gate(throwing_recovery);
    Archive throwing_archive;
    StartupGatedBackupArchiveStore throwing_store(throwing_archive, throwing_gate);
    RegistrationLifecycle throwing_registration;
    throwing_registration.quiesce = true;
    throwing_registration.broker_quiesce = true;
    {
        BackupMountLifecycleAdapter throwing_adapter(
            throwing_store, unused_resolver, nullptr, &throwing_registration);
        Check(throwing_adapter.Register(), "exception rollback adapter registers");
        throwing_recovery.throw_on_recover = true;
        Check(adamz_backup_notify_mount_succeeded("/verified/usb") ==
                  ADAMZ_BACKUP_MOUNT_FAILED &&
              throwing_registration.releases == 1,
              "recovery exception triggers verified registration rollback");
        throwing_recovery.throw_on_recover = false;
        Check(throwing_adapter.Shutdown(),
              "shutdown succeeds after exception rollback completed");
    }
    // The canonical generation-bound reference emitted by the production
    // archive-location provider is accepted by the mount adapter.
    Recovery canonical_recovery;
    BackupArchiveStartupRecovery canonical_gate(canonical_recovery);
    Archive canonical_archive;
    StartupGatedBackupArchiveStore canonical_store(canonical_archive, canonical_gate);
    RegistrationLifecycle canonical_registration;
    canonical_registration.quiesce = true;
    canonical_registration.broker_quiesce = true;
    canonical_registration.returned_destination =
        "adb-dest-v1/746573742e70726f7669646572/6f70617175652d766f6c756d65/7";
    {
        BackupMountLifecycleAdapter canonical_adapter(
            canonical_store, unused_resolver, nullptr, &canonical_registration);
        Check(canonical_adapter.Register(), "canonical-reference adapter registers");
        Check(adamz_backup_notify_mount_succeeded("/verified/usb") ==
                  ADAMZ_BACKUP_MOUNT_READY &&
              canonical_recovery.last_destination == canonical_registration.returned_destination,
              "canonical generation-bound opaque destination reaches archive recovery");
        Check(adamz_backup_notify_unmount_started("/verified/usb") ==
                  ADAMZ_BACKUP_MOUNT_READY && canonical_registration.releases == 1,
              "canonical destination is safely quiesced and released");
        Check(canonical_adapter.Shutdown(),
              "canonical-reference adapter shuts down cleanly");
    }

    // A custom verified-mount provider is an extension boundary: malformed
    // opaque destinations must never reach archive recovery.
    Recovery malformed_recovery;
    BackupArchiveStartupRecovery malformed_gate(malformed_recovery);
    Archive malformed_archive;
    StartupGatedBackupArchiveStore malformed_store(malformed_archive, malformed_gate);
    RegistrationLifecycle malformed_registration;
    malformed_registration.quiesce = true;
    malformed_registration.broker_quiesce = true;
    malformed_registration.returned_destination = "../outside";
    {
        BackupMountLifecycleAdapter malformed_adapter(
            malformed_store, unused_resolver, nullptr, &malformed_registration);
        Check(malformed_adapter.Register(), "malformed-reference adapter registers");
        Check(adamz_backup_notify_mount_succeeded("/verified/usb") ==
                  ADAMZ_BACKUP_MOUNT_FAILED &&
              malformed_recovery.calls == 0 &&
              malformed_registration.releases == 1,
              "malformed verified destination is rejected and rolled back before archive access");
        Check(malformed_adapter.Shutdown(),
              "malformed destination rollback leaves no active mount behind");
    }

    std::cout << "Backup mount lifecycle adapter tests passed\n";
    return 0;
}
