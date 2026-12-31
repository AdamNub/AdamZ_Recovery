#include "adamz/backup/backup_runtime.h"
#include "adamz/backup/backup_mount_lifecycle.h"

#include <fcntl.h>
#include <unistd.h>

#include <cstdlib>
#include <string>
#include <vector>

using namespace adamz::backup;

namespace {
class Locations final : public IBackupArchiveLocationProvider {
public:
    explicit Locations(std::string path) : path_(std::move(path)) {}
    adamz::core::Result<int> OpenDestinationDirectory(const std::string&) override {
        const int fd = open(path_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd < 0) return Failure();
        return adamz::core::Result<int>::Success(fd);
    }
    adamz::core::Result<int> OpenBackupDirectory(const std::string&) override {
        return OpenDestinationDirectory({});
    }
    adamz::core::Result<std::string> MakeBackupReference(
        const std::string&, const std::string& name) override {
        return adamz::core::Result<std::string>::Success("backup:" + name);
    }
private:
    static adamz::core::Result<int> Failure() {
        return adamz::core::Result<int>::Failure(
            {adamz::core::ErrorCode::kIoFailure, "open failed", {}, false, false});
    }
    std::string path_;
};
class Tokens final : public IBackupArchiveTokenProvider {
public:
    adamz::core::Result<std::string> GenerateToken() override {
        return adamz::core::Result<std::string>::Success("test-token");
    }
};
class Partitions final : public IBackupPartitionSource {
public:
    adamz::core::Result<BackupDeviceSnapshot> Snapshot() override {
        return adamz::core::Result<BackupDeviceSnapshot>::Failure(
            {adamz::core::ErrorCode::kUnsupportedCapability, "unused", {}, false, false});
    }
    adamz::core::Result<std::vector<std::uint8_t>> Read(
        const std::string&, std::uint64_t, std::uint64_t, std::uint32_t) override {
        return adamz::core::Result<std::vector<std::uint8_t>>::Failure(
            {adamz::core::ErrorCode::kUnsupportedCapability, "unused", {}, false, false});
    }
};
class Digests final : public IBackupDigestProvider {
public:
    adamz::core::Result<std::unique_ptr<IBackupDigestSession>> CreateSha256() override {
        return adamz::core::Result<std::unique_ptr<IBackupDigestSession>>::Failure(
            {adamz::core::ErrorCode::kUnsupportedCapability, "unused", {}, false, false});
    }
};
class Approvals final : public IBackupApprovalGate {
public:
    adamz::core::Result<bool> ConsumeCreateApproval(
        const std::string&, const std::string&, std::uint64_t,
        const std::vector<std::string>&, const std::string&) override {
        return adamz::core::Result<bool>::Success(false);
    }
};
class Clock final : public IBackupClock {
public:
    std::string NowUtc() const override { return "2026-12-29T00:00:00Z"; }
};
class Participant final : public IBackupDestinationLifecycleParticipant {
public:
    adamz::core::Result<std::uint32_t> OnDestinationMounted(
        const std::string& destination) override {
        ++mounts;
        last_destination = destination;
        return adamz::core::Result<std::uint32_t>::Success(0);
    }
    adamz::core::Result<bool> OnDestinationUnmounting(
        const std::string& destination) override {
        ++unmounts;
        last_destination = destination;
        return adamz::core::Result<bool>::Success(true);
    }
    int mounts{0};
    int unmounts{0};
    std::string last_destination;
};
}  // namespace

int main() {
    char directory[] = "/tmp/adamz-backup-runtime-XXXXXX";
    char* created = mkdtemp(directory);
    if (created == nullptr) return 1;

    Locations locations(created);
    Tokens tokens;
    Partitions partitions;
    Digests digests;
    Approvals approvals;
    Clock clock;
    Participant file_backup;
    BackupRuntime runtime(locations, tokens, partitions, digests, approvals, clock,
                          {{"/data", "backup:data"}}, &file_backup);
    if (!runtime.RegisterTwrpRuntimeInitializer() || runtime.initialized()) {
        rmdir(created);
        return 2;
    }
    if (adamz_backup_initialize_runtime() != ADAMZ_BACKUP_MOUNT_READY ||
        !runtime.initialized() || runtime.ready()) {
        runtime.Stop();
        rmdir(created);
        return 3;
    }

    const char* mounted[] = {"/data", "/system"};
    const int startup = adamz_backup_notify_recovery_startup(mounted, 2);
    if (startup != ADAMZ_BACKUP_MOUNT_READY || !runtime.ready() ||
        file_backup.mounts != 1 || file_backup.last_destination != "backup:data") {
        runtime.Stop();
        rmdir(created);
        return 4;
    }

    if (!runtime.Stop()) { rmdir(created); return 5; }
    if (runtime.initialized() || runtime.ready() || file_backup.unmounts != 1 ||
        adamz_backup_notify_recovery_startup(mounted, 2) !=
            ADAMZ_BACKUP_MOUNT_NOT_HANDLED ||
        adamz_backup_initialize_runtime() != ADAMZ_BACKUP_MOUNT_NOT_HANDLED) {
        rmdir(created);
        return 5;
    }
    rmdir(created);
    return 0;
}
