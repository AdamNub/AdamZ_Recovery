#include "adamz/backup/file_backup_runtime.h"
#include "adamz/backup/backup_mount_lifecycle.h"
#include "adamz/backup/backup_mount_lifecycle_startup_coordinator.h"

#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace adamz;

namespace {
class Directories final : public storage::IStorageDirectoryProvider {
public:
    explicit Directories(std::string path) : path_(std::move(path)) {}
    core::Result<storage::StorageDirectoryHandle> OpenLocationDirectory(
        const storage::StorageLocation&) override {
        const int fd = open(path_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0) return core::Result<storage::StorageDirectoryHandle>::Failure(
            {core::ErrorCode::kIoFailure, "open source", {}, false, false});
        struct stat root{};
        if (fstat(fd, &root) != 0) {
            close(fd);
            return core::Result<storage::StorageDirectoryHandle>::Failure(
                {core::ErrorCode::kIoFailure, "stat source", {}, false, false});
        }
        storage::StorageMountIdentity identity;
        identity.filesystem_identity = "runtime-test-filesystem";
        identity.root_device_id = static_cast<std::uint64_t>(root.st_dev);
        identity.root_inode_id = static_cast<std::uint64_t>(root.st_ino);
        identity.stable_across_restart = true;
        return core::Result<storage::StorageDirectoryHandle>::Success(
            {fd, 7, std::make_shared<int>(7), std::move(identity)});
    }
private:
    std::string path_;
};
class Tokens final : public storage::IStorageOpaqueTokenProvider,
                     public backup::IBackupArchiveTokenProvider {
public:
    core::Result<std::string> GenerateToken() override {
        return core::Result<std::string>::Success("runtime-token-" + std::to_string(++next_));
    }
private:
    unsigned int next_{0};
};
class Locations final : public backup::IBackupArchiveLocationProvider {
public:
    explicit Locations(std::string path) : path_(std::move(path)) {}
    core::Result<int> OpenDestinationDirectory(const std::string& ref) override {
        if (ref != "destination") return core::Result<int>::Failure(
            {core::ErrorCode::kInvalidArgument, "unknown destination", {}, false, false});
        const int fd = open(path_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        return fd < 0 ? core::Result<int>::Failure(
            {core::ErrorCode::kIoFailure, "open destination", {}, false, false}) :
            core::Result<int>::Success(fd);
    }
    core::Result<int> OpenBackupDirectory(const std::string& ref) override {
        if (ref.rfind("backup:", 0) != 0) return core::Result<int>::Failure(
            {core::ErrorCode::kInvalidArgument, "bad backup reference", {}, false, false});
        const std::string name = ref.substr(7);
        if (name.empty() || name.find('/') != std::string::npos || name == "." || name == "..")
            return core::Result<int>::Failure(
                {core::ErrorCode::kInvalidArgument, "bad backup name", {}, false, false});
        const int root = open(path_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (root < 0) return core::Result<int>::Failure(
            {core::ErrorCode::kIoFailure, "open root", {}, false, false});
        const int fd = openat(root, name.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        close(root);
        return fd < 0 ? core::Result<int>::Failure(
            {core::ErrorCode::kIoFailure, "open backup", {}, false, false}) :
            core::Result<int>::Success(fd);
    }
    core::Result<std::string> MakeBackupReference(
        const std::string& destination, const std::string& name) override {
        if (destination != "destination" || name.empty() || name.find('/') != std::string::npos)
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kInvalidArgument, "bad backup name", {}, false, false});
        return core::Result<std::string>::Success("backup:" + name);
    }
    core::Result<std::string> DestinationReferenceForBackup(
        const std::string& reference) override {
        if (reference.rfind("backup:", 0) != 0)
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kInvalidArgument, "bad backup reference", {}, false, false});
        return core::Result<std::string>::Success("destination");
    }
private:
    std::string path_;
};
class DigestSession final : public backup::IBackupDigestSession {
public:
    core::Result<bool> Update(const std::vector<std::uint8_t>& bytes) override {
        for (const auto byte : bytes) { value_ ^= byte; value_ *= 1099511628211ULL; }
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> Finish() override {
        std::string out(64, '0');
        for (int i = 0; i < 16; ++i) out[63 - i] = "0123456789abcdef"[(value_ >> (i * 4)) & 15];
        return core::Result<std::string>::Success(out);
    }
private:
    std::uint64_t value_{1469598103934665603ULL};
};
class Digests final : public backup::IBackupDigestProvider {
public:
    core::Result<std::unique_ptr<backup::IBackupDigestSession>> CreateSha256() override {
        std::unique_ptr<backup::IBackupDigestSession> session(new DigestSession());
        return core::Result<std::unique_ptr<backup::IBackupDigestSession>>::Success(std::move(session));
    }
};
class Approval final : public backup::IFileBackupApprovalGate {
public:
    core::Result<bool> ConsumeApproval(const std::string& authorization,
        const std::string& destination, const std::vector<std::string>& selection) override {
        return core::Result<bool>::Success(authorization == "one-time-approval" &&
            destination == "destination" && selection.size() == 1);
    }
};
class RestoreEnablement final : public backup::IFileRestoreEnablementPolicy {
public:
    core::Result<bool> IsRestoreEnabled(
        const std::string& backup_reference, const std::string& manifest_fingerprint,
        const std::string& backup_destination,
        const storage::StorageLocation& location, const std::string& target,
        std::uint64_t generation) const override {
        return core::Result<bool>::Success(
            backup_reference.rfind("backup:", 0) == 0 && !manifest_fingerprint.empty() &&
            backup_destination == "destination" &&
            location.provider_id == "test" && location.opaque_location_id == "source" &&
            target == "source-target" && generation == 7);
    }
};
class RestoreApproval final : public backup::IFileRestoreApprovalGate {
public:
    core::Result<bool> ConsumeRestoreApproval(
        const std::string& authorization, const std::string& backup,
        const std::string& fingerprint, const std::string& target,
        std::uint64_t generation, const std::string& name,
        const std::vector<std::string>& selection) override {
        return core::Result<bool>::Success(
            authorization == "one-time-restore" && backup.rfind("backup:", 0) == 0 &&
            !fingerprint.empty() && target == "source-target" && generation == 7 &&
            name == "Restored" && selection == std::vector<std::string>{"hello.txt"});
    }
};
class PartitionRecovery final : public backup::IBackupArchiveStartupRecovery {
public:
    core::Result<std::uint32_t> RecoverStaleTransactions(
        const std::string&) override {
        ++calls;
        return core::Result<std::uint32_t>::Success(0);
    }
    int calls{0};
};
class PartitionArchive final : public backup::IBackupArchiveStore {
public:
    core::Result<std::string> Begin(const std::string&, const std::string&,
        std::uint64_t) override {
        return core::Result<std::string>::Success("unused");
    }
    core::Result<bool> WriteChunk(const std::string&, const std::string&,
        std::uint64_t, const std::vector<std::uint8_t>&) override {
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> Commit(const std::string&,
        const backup::BackupManifest&) override {
        return core::Result<std::string>::Success("unused");
    }
    core::Result<bool> Abort(const std::string&) override {
        return core::Result<bool>::Success(true);
    }
    core::Result<backup::BackupManifest> LoadManifest(const std::string&) override {
        return core::Result<backup::BackupManifest>::Success({});
    }
    core::Result<std::vector<std::uint8_t>> ReadChunk(const std::string&,
        const std::string&, std::uint64_t, std::uint32_t) override {
        return core::Result<std::vector<std::uint8_t>>::Success({});
    }
};
}  // namespace

int main() {
    char source_template[] = "/tmp/adamz-file-runtime-source-XXXXXX";
    char destination_template[] = "/tmp/adamz-file-runtime-dest-XXXXXX";
    char* source = mkdtemp(source_template);
    char* destination = mkdtemp(destination_template);
    if (!source || !destination) return 1;

    const int source_fd = open(source, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (source_fd < 0) return 10;
    const int file_fd = openat(source_fd, "hello.txt", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (file_fd < 0 || write(file_fd, "hello", 5) != 5) return 11;
    close(file_fd);
    close(source_fd);

    Directories directories(source);
    Tokens tokens;
    Locations locations(destination);
    Digests digests;
    Approval approvals;
    RestoreApproval restore_approvals;
    RestoreEnablement restore_enablement;
    backup::FileBackupRuntime runtime(
        {"test", "source"}, directories, tokens, locations, tokens, digests,
        approvals, backup::FileBackupLimits{}, &restore_approvals, &restore_enablement);

    if (runtime.IsDestinationReady("destination")) return 2;
    auto blocked = runtime.Create("destination", {"entry"}, "approval");
    if (blocked.ok() || blocked.error().code != core::ErrorCode::kPreconditionFailed)
        return 3;
    auto restore_blocked = runtime.Restore(
        "destination", "backup:unavailable", {"test", "source"},
        "source-target", 7, "BlockedRestore", {"hello.txt"}, "one-time-restore");
    if (restore_blocked.ok() ||
        restore_blocked.error().code != core::ErrorCode::kPreconditionFailed)
        return 18;

    auto recovered = runtime.RecoverDestination("destination");
    if (!recovered.ok() || recovered.value() != 0 ||
        !runtime.IsDestinationReady("destination")) return 4;

    // An empty selection is rejected by the service after the destination gate.
    auto invalid_selection = runtime.Create("destination", {}, "approval");
    if (invalid_selection.ok()) return 5;

    if (!runtime.InvalidateDestination("destination") ||
        runtime.IsDestinationReady("destination")) return 6;
    auto blocked_after_unmount = runtime.Create("destination", {"entry"}, "approval");
    if (blocked_after_unmount.ok() ||
        blocked_after_unmount.error().code != core::ErrorCode::kPreconditionFailed)
        return 7;

    // Exercise the actual shared TWRP mount coordinator with this file
    // runtime registered as its additional backup lifecycle participant.
    PartitionRecovery partition_recovery;
    backup::BackupArchiveStartupRecovery partition_gate(partition_recovery);
    PartitionArchive partition_archive;
    backup::StartupGatedBackupArchiveStore partition_store(
        partition_archive, partition_gate);
    backup::ConfiguredBackupMountDestinationResolver resolver({
        {"/backup", "destination"},
    });
    backup::BackupMountLifecycleStartupCoordinator coordinator(
        partition_store, resolver, &runtime);
    if (!coordinator.Start({"/backup"}) || !coordinator.ready() ||
        !runtime.IsDestinationReady("destination") ||
        !partition_gate.IsReady("destination") || partition_recovery.calls != 1)
        return 8;
    std::string next_page;
    auto root_entries = runtime.ListRoot({}, &next_page);
    if (!root_entries.ok() || root_entries.value().size() != 1 ||
        root_entries.value()[0].name != "hello.txt") return 10;
    auto backup = runtime.Create("destination",
        {root_entries.value()[0].opaque_entry_id}, "one-time-approval");
    if (!backup.ok() || backup.value().rfind("backup:", 0) != 0) return 11;
    const std::string archive_name = backup.value().substr(7);
    const std::string archived_file = std::string(destination) + "/" + archive_name + "/payload/hello.txt";
    const int archived_fd = open(archived_file.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (archived_fd < 0) return 12;
    char archived_contents[5]{};
    const ssize_t archived_size = read(archived_fd, archived_contents, sizeof(archived_contents));
    close(archived_fd);
    if (archived_size != 5 || std::string(archived_contents, 5) != "hello") return 13;
    auto wrong_archive_destination = runtime.Restore(
        "other-destination", backup.value(), {"test", "source"}, "source-target", 7,
        "WrongDestination", {"hello.txt"}, "one-time-restore");
    if (wrong_archive_destination.ok() ||
        wrong_archive_destination.error().code != core::ErrorCode::kPreconditionFailed)
        return 20;
    auto restore_before_target_recovery = runtime.Restore(
        "destination", backup.value(), {"test", "source"}, "source-target", 7,
        "BeforeTargetRecovery", {"hello.txt"}, "one-time-restore");
    if (restore_before_target_recovery.ok() ||
        restore_before_target_recovery.error().code != core::ErrorCode::kPreconditionFailed)
        return 22;

    // Recovery bootstrap must reconcile the target volume before the UI
    // advertises file/folder restore for this mount generation.
    auto target_recovery = runtime.RecoverRestoreTarget(
        backup.value(), {"test", "source"}, "source-target", 7);
    if (!target_recovery.ok() || !target_recovery.value() ||
        !runtime.IsRestoreTargetReady("source-target", 7)) return 21;
    auto restored = runtime.Restore(
        "destination", backup.value(), {"test", "source"}, "source-target", 7,
        "Restored", {"hello.txt"}, "one-time-restore");
    if (!restored.ok() || restored.value() != "Restored") {
        std::cerr << "DEBUG file restore runtime: "
                  << (restored.ok() ? restored.value() : restored.error().message)
                  << " code=" << (restored.ok() ? -1 : static_cast<int>(restored.error().code))
                  << '\\n';
        return 15;
    }
    const std::string restored_file = std::string(source) + "/Restored/hello.txt";
    const int restored_fd = open(restored_file.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (restored_fd < 0) return 16;
    char restored_contents[5]{};
    const ssize_t restored_size = read(restored_fd, restored_contents, sizeof(restored_contents));
    close(restored_fd);
    if (restored_size != 5 || std::string(restored_contents, 5) != "hello") return 17;
    if (!runtime.InvalidateRestoreTarget("source-target", 7) ||
        runtime.IsRestoreTargetReady("source-target", 7)) return 23;
    auto stale_target_restore = runtime.Restore(
        "destination", backup.value(), {"test", "source"}, "source-target", 7,
        "AfterTargetInvalidation", {"hello.txt"}, "one-time-restore");
    if (stale_target_restore.ok() ||
        stale_target_restore.error().code != core::ErrorCode::kPreconditionFailed ||
        access((std::string(source) + "/AfterTargetInvalidation").c_str(), F_OK) == 0)
        return 24;

    coordinator.Stop();
    if (runtime.IsDestinationReady("destination") ||
        partition_gate.IsReady("destination")) return 9;

    backup::FileBackupRuntime disabled_runtime(
        {"test", "source"}, directories, tokens, locations, tokens, digests,
        approvals, backup::FileBackupLimits{}, &restore_approvals);
    auto disabled_restore = disabled_runtime.Restore(
        "destination", backup.value(), {"test", "source"}, "source-target", 7,
        "DisabledRestore", {"hello.txt"}, "one-time-restore");
    if (disabled_restore.ok() ||
        disabled_restore.error().code != core::ErrorCode::kUnsupportedCapability)
        return 19;

    const std::string archive_dir = std::string(destination) + "/" + archive_name;
    if (unlink(archived_file.c_str()) != 0 ||
        unlink((archive_dir + "/manifest.bin").c_str()) != 0 ||
        rmdir((archive_dir + "/payload").c_str()) != 0 ||
        rmdir(archive_dir.c_str()) != 0 ||
        unlink((std::string(source) + "/hello.txt").c_str()) != 0 ||
        unlink(restored_file.c_str()) != 0 ||
        rmdir((std::string(source) + "/Restored").c_str()) != 0 ||
        rmdir((std::string(source) + "/.adamz-restore-private").c_str()) != 0 ||
        rmdir(source) != 0 || rmdir(destination) != 0) return 14;
    return 0;
}
