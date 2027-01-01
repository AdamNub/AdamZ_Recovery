#include "adamz/backup/backup_production_runtime.h"
#include "adamz/backup/backup_mount_lifecycle.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <iostream>
#include <unistd.h>

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>
#include <utility>

using namespace adamz::backup;
using namespace adamz::storage;
namespace core = adamz::core;

namespace {
class Tokens final : public IBackupArchiveTokenProvider {
public:
    core::Result<std::string> GenerateToken() override {
        return core::Result<std::string>::Success("production-test-" + std::to_string(++next));
    }
    int next{0};
};
class Digests final : public IBackupDigestProvider {
public:
    core::Result<std::unique_ptr<IBackupDigestSession>> CreateSha256() override {
        return core::Result<std::unique_ptr<IBackupDigestSession>>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "not used by startup recovery", "", false, false});
    }
};
class Partitions final : public IBackupPartitionSource {
public:
    core::Result<BackupDeviceSnapshot> Snapshot() override {
        return core::Result<BackupDeviceSnapshot>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "not used in composition test", "", false, false});
    }
    core::Result<std::vector<std::uint8_t>> Read(
        const std::string&, std::uint64_t, std::uint64_t, std::uint32_t) override {
        return core::Result<std::vector<std::uint8_t>>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "not used in composition test", "", false, false});
    }
};
class PartitionApprovals final : public IBackupApprovalGate {
public:
    core::Result<bool> ConsumeCreateApproval(
        const std::string&, const std::string&, std::uint64_t,
        const std::vector<std::string>&, const std::string&) override {
        return core::Result<bool>::Success(false);
    }
};
class FileApprovals final : public IFileBackupApprovalGate {
public:
    core::Result<bool> ConsumeApproval(
        const std::string&, const std::string&,
        const std::vector<std::string>&) override {
        return core::Result<bool>::Success(false);
    }
};
class Clock final : public IBackupClock {
public:
    std::string NowUtc() const override { return "2026-12-31T00:00:00Z"; }
};
class FixtureMountIdentityVerifier final
    : public IStorageMountIdentityVerifier {
public:
    core::Result<bool> Verify(
        int directory_fd, const StorageMountIdentity& identity) const override {
        struct stat info {};
        if (fstat(directory_fd, &info) != 0)
            return core::Result<bool>::Failure(
                {core::ErrorCode::kIoFailure, "fixture fstat failed", "", false, false});
        return core::Result<bool>::Success(
            identity.filesystem_identity == "production-fixture-filesystem" &&
            identity.root_device_id == static_cast<std::uint64_t>(info.st_dev) &&
            identity.root_inode_id == static_cast<std::uint64_t>(info.st_ino) &&
            identity.stable_across_restart);
    }
};
class VerifiedMounts final : public IBackupVerifiedMountSource {
public:
    explicit VerifiedMounts(std::string root) : root_(std::move(root)) {}
    core::Result<VerifiedBackupMount> AcquireVerifiedMount(
        const std::string& mount_point) override {
        if (mount_point != "/storage/test")
            return core::Result<VerifiedBackupMount>::Failure(
                {core::ErrorCode::kTargetNotFound, "not a backup destination", "", false, false});
        const int fd = open(root_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0) return core::Result<VerifiedBackupMount>::Failure(
            {core::ErrorCode::kIoFailure, "test root open failed", "", false, false});
        struct stat info {};
        if (fstat(fd, &info) != 0) {
            close(fd);
            return core::Result<VerifiedBackupMount>::Failure(
                {core::ErrorCode::kIoFailure, "test root stat failed", "", false, false});
        }
        return core::Result<VerifiedBackupMount>::Success(
            {{"test.provider", "test-volume"}, fd, generation,
             {"production-fixture-filesystem",
              static_cast<std::uint64_t>(info.st_dev),
              static_cast<std::uint64_t>(info.st_ino), true}});
    }
    core::Result<bool> QuiesceVerifiedMount(
        const std::string& mount_point, const StorageLocation& location,
        std::uint64_t mount_generation, std::chrono::milliseconds timeout) override {
        if (timeout <= std::chrono::milliseconds::zero() ||
            mount_point != "/storage/test" ||
            location.opaque_location_id != "test-volume" ||
            mount_generation != generation) {
            return core::Result<bool>::Failure(
                {core::ErrorCode::kPreconditionFailed, "verified mount mismatch", "", false, false});
        }
        ++quiesce_calls;
        if (fail_quiesce) return core::Result<bool>::Failure(
            {core::ErrorCode::kTimeout, "injected verified-mount drain timeout", "", true, false});
        return core::Result<bool>::Success(true);
    }
    std::string root_;
    std::uint64_t generation{1};
    int quiesce_calls{0};
    bool fail_quiesce{false};
};
}

int main() {
    char root_template[] = "/tmp/adamz-backup-production-XXXXXX";
    char* root = mkdtemp(root_template);
    if (root == nullptr) return 1;

    const StorageLocation source_location{"test.provider", "test-volume"};
    VerifiedMounts verified_mounts(root);
    Tokens tokens;
    Digests digests;
    Partitions partitions;
    PartitionApprovals partition_approvals;
    FileApprovals file_approvals;
    Clock clock;
    FixtureMountIdentityVerifier identity_verifier;

    {
        BackupProductionRuntime runtime(
            source_location, verified_mounts, tokens, digests, partitions,
            partition_approvals, file_approvals, clock,
            nullptr, nullptr, &identity_verifier);
        if (!runtime.RegisterTwrpRuntimeInitializer()) { std::cerr << "production runtime test failed at stage 2\n"; return 2; }
        if (adamz_backup_initialize_runtime() != ADAMZ_BACKUP_MOUNT_READY)
            { std::cerr << "production runtime test failed at stage 3\n"; return 3; }

        const char* mounted[] = {"/storage/test", "/system"};
        if (adamz_backup_notify_recovery_startup(mounted, 2) !=
                ADAMZ_BACKUP_MOUNT_READY || !runtime.ready()) { std::cerr << "production runtime test failed at stage 4\n"; return 4; }

        auto destination = runtime.MakeDestinationReference(source_location, 1);
        if (!destination.ok() ||
            !runtime.file_backup().IsDestinationReady(destination.value())) { std::cerr << "production runtime test failed at stage 5\n"; return 5; }
        auto restore_disabled = runtime.file_backup().Restore(
            destination.value(), "backup:unavailable", source_location,
            destination.value(), 1, "RestoreDisabled", {"file.txt"}, "approval");
        if (restore_disabled.ok() ||
            restore_disabled.error().code != core::ErrorCode::kUnsupportedCapability)
            { std::cerr << "production runtime unexpectedly enabled restore\n"; return 9; }

        // A failed verified-source drain must propagate through the entire
        // production runtime and keep TWRP's unmount callback installed.
        verified_mounts.fail_quiesce = true;
        if (runtime.Stop() || runtime.ready() ||
            runtime.file_backup().IsDestinationReady(destination.value()) ||
            adamz_backup_notify_mount_succeeded("/storage/test") !=
                ADAMZ_BACKUP_MOUNT_FAILED ||
            adamz_backup_notify_unmount_started("/storage/test") !=
                ADAMZ_BACKUP_MOUNT_FAILED) {
            std::cerr << "production runtime did not fail closed on drain timeout\n";
            return 6;
        }

        verified_mounts.fail_quiesce = false;
        if (adamz_backup_notify_unmount_started("/storage/test") !=
                ADAMZ_BACKUP_MOUNT_READY ||
            verified_mounts.quiesce_calls != 3 ||
            !runtime.Stop() || runtime.ready()) {
            std::cerr << "production runtime shutdown retry failed\n";
            return 7;
        }
    }

    if (rmdir(root) != 0) { std::cerr << "production runtime test failed at stage 8\n"; return 8; }
    return 0;
}
