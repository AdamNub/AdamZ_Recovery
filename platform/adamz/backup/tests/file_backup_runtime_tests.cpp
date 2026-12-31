#include "adamz/backup/file_backup_runtime.h"

#include <fcntl.h>
#include <unistd.h>

#include <cstdlib>
#include <memory>
#include <string>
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
        return core::Result<storage::StorageDirectoryHandle>::Success({fd, 7});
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
    core::Result<int> OpenBackupDirectory(const std::string&) override {
        return core::Result<int>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "unused", {}, false, false});
    }
    core::Result<std::string> MakeBackupReference(
        const std::string&, const std::string&) override {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "unused", {}, false, false});
    }
private:
    std::string path_;
};
class Digests final : public backup::IBackupDigestProvider {
public:
    core::Result<std::unique_ptr<backup::IBackupDigestSession>> CreateSha256() override {
        return core::Result<std::unique_ptr<backup::IBackupDigestSession>>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "unused", {}, false, false});
    }
};
class Approval final : public backup::IFileBackupApprovalGate {
public:
    core::Result<bool> ConsumeApproval(const std::string&, const std::string&,
        const std::vector<std::string>&) override {
        return core::Result<bool>::Success(false);
    }
};
}  // namespace

int main() {
    char source_template[] = "/tmp/adamz-file-runtime-source-XXXXXX";
    char destination_template[] = "/tmp/adamz-file-runtime-dest-XXXXXX";
    char* source = mkdtemp(source_template);
    char* destination = mkdtemp(destination_template);
    if (!source || !destination) return 1;

    Directories directories(source);
    Tokens tokens;
    Locations locations(destination);
    Digests digests;
    Approval approvals;
    backup::FileBackupRuntime runtime(
        {"test", "source"}, directories, tokens, locations, tokens, digests, approvals);

    if (runtime.IsDestinationReady("destination")) return 2;
    auto blocked = runtime.Create("destination", {"entry"}, "approval");
    if (blocked.ok() || blocked.error().code != core::ErrorCode::kPreconditionFailed)
        return 3;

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

    rmdir(source);
    rmdir(destination);
    return 0;
}
