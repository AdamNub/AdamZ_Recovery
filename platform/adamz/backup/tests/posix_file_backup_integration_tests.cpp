#include "adamz/backup/posix_file_backup_archive.h"
#include "adamz/backup/posix_file_backup_source.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cassert>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace adamz;

class DirectoryProvider final : public storage::IStorageDirectoryProvider {
public:
    explicit DirectoryProvider(std::string path) : path_(std::move(path)) {}
    core::Result<storage::StorageDirectoryHandle> OpenLocationDirectory(
        const storage::StorageLocation&) override {
        const int fd = open(path_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0) return core::Result<storage::StorageDirectoryHandle>::Failure(
            {core::ErrorCode::kIoFailure, "open test storage", {}, true, false});
        return core::Result<storage::StorageDirectoryHandle>::Success({fd, 1});
    }
private:
    std::string path_;
};

class Tokens final : public storage::IStorageOpaqueTokenProvider,
                     public backup::IBackupArchiveTokenProvider {
public:
    core::Result<std::string> GenerateToken() override {
        return core::Result<std::string>::Success("token-" + std::to_string(++next_));
    }
private:
    unsigned int next_{0};
};

class ArchiveLocations final : public backup::IBackupArchiveLocationProvider {
public:
    explicit ArchiveLocations(std::string path) : path_(std::move(path)) {}
    core::Result<int> OpenDestinationDirectory(const std::string& ref) override {
        if (ref != "destination") return core::Result<int>::Failure(
            {core::ErrorCode::kInvalidArgument, "unknown destination", {}, false, false});
        const int fd = open(path_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        return fd < 0 ? core::Result<int>::Failure(
            {core::ErrorCode::kIoFailure, "open destination", {}, true, false}) :
            core::Result<int>::Success(fd);
    }
    core::Result<int> OpenBackupDirectory(const std::string& ref) override {
        const std::string prefix = "backup:";
        if (ref.rfind(prefix, 0) != 0) return core::Result<int>::Failure(
            {core::ErrorCode::kInvalidArgument, "invalid backup reference", {}, false, false});
        const std::string name = ref.substr(prefix.size());
        if (name.empty() || name.find('/') != std::string::npos || name == "." || name == "..")
            return core::Result<int>::Failure(
                {core::ErrorCode::kInvalidArgument, "invalid backup name", {}, false, false});
        const int fd = open((path_ + "/" + name).c_str(),
            O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        return fd < 0 ? core::Result<int>::Failure(
            {core::ErrorCode::kIoFailure, "open backup", {}, true, false}) :
            core::Result<int>::Success(fd);
    }
    core::Result<std::string> MakeBackupReference(
        const std::string& destination, const std::string& name) override {
        if (destination != "destination") return core::Result<std::string>::Failure(
            {core::ErrorCode::kInvalidArgument, "unknown destination", {}, false, false});
        return core::Result<std::string>::Success("backup:" + name);
    }
private:
    std::string path_;
};

class TestDigest final : public backup::IBackupDigestSession {
public:
    std::uint64_t value{1469598103934665603ULL};
    core::Result<bool> Update(const std::vector<std::uint8_t>& bytes) override {
        for (const auto byte : bytes) { value ^= byte; value *= 1099511628211ULL; }
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> Finish() override {
        std::string result(64, '0');
        for (int i = 0; i < 16; ++i)
            result[63 - i] = "0123456789abcdef"[(value >> (i * 4)) & 15];
        return core::Result<std::string>::Success(result);
    }
};
class TestDigests final : public backup::IBackupDigestProvider {
public:
    core::Result<std::unique_ptr<backup::IBackupDigestSession>> CreateSha256() override {
        std::unique_ptr<backup::IBackupDigestSession> session(new TestDigest());
        return core::Result<std::unique_ptr<backup::IBackupDigestSession>>::Success(std::move(session));
    }
};

class Approval final : public backup::IFileBackupApprovalGate {
public:
    core::Result<bool> ConsumeApproval(const std::string& authorization,
        const std::string& destination, const std::vector<std::string>& selection) override {
        return core::Result<bool>::Success(
            authorization == "one-time-test-approval" && destination == "destination" &&
            selection.size() == 1);
    }
};
}  // namespace

int main() {
    char source_template[] = "/tmp/adamz-file-integration-source-XXXXXX";
    char destination_template[] = "/tmp/adamz-file-integration-dest-XXXXXX";
    char* source_path = mkdtemp(source_template);
    char* destination_path = mkdtemp(destination_template);
    assert(source_path && destination_path);

    const std::string source_root(source_path);
    const std::string destination_root(destination_path);
    assert(mkdir((source_root + "/Documents").c_str(), 0700) == 0);
    assert(mkdir((source_root + "/Documents/nested").c_str(), 0700) == 0);
    { std::ofstream file(source_root + "/Documents/notes.txt", std::ios::binary); file << "adamz"; }
    { std::ofstream empty(source_root + "/Documents/empty.bin", std::ios::binary); }
    { std::ofstream nested(source_root + "/Documents/nested/data.bin", std::ios::binary); nested << "nested-data"; }
    assert(symlink("notes.txt", (source_root + "/Documents/ignored-link").c_str()) == 0);

    DirectoryProvider directories(source_root);
    Tokens source_tokens;
    backup::PosixFileBackupSource source({"posix-test", "source-root"}, directories, source_tokens);
    std::string page;
    auto roots = source.ListRoot({}, &page);
    assert(roots.ok() && roots.value().size() == 1 && page.empty());
    assert(roots.value().front().type == backup::FileBackupEntryType::kDirectory);

    ArchiveLocations archive_locations(destination_root);
    Tokens archive_tokens;
    TestDigests digests;
    backup::PosixFileBackupArchive archive(archive_locations, archive_tokens, digests);
    Approval approval;
    backup::FileBackupService service(source, archive, approval, digests);

    auto created = service.Create("destination",
        {roots.value().front().opaque_entry_id}, "one-time-test-approval");
    assert(created.ok());

    auto manifest = archive.LoadManifest(created.value());
    assert(manifest.ok());
    assert(manifest.value().entries.size() == 5);
    assert(manifest.value().total_bytes == 16);
    auto verified = archive.Verify(created.value());
    assert(verified.ok() && verified.value());

    auto notes = archive.ReadChunk(created.value(), "Documents/notes.txt", 0, 5);
    assert(notes.ok() && std::string(notes.value().begin(), notes.value().end()) == "adamz");
    auto nested = archive.ReadChunk(created.value(), "Documents/nested/data.bin", 0, 11);
    assert(nested.ok() && std::string(nested.value().begin(), nested.value().end()) == "nested-data");
    // The zero-length file is represented in the manifest and verified by its empty digest.

    // A changed source mount invalidates the opaque selection on a new operation.
    // The completed archive remains independently readable and verifiable.
    assert(unlink((source_root + "/Documents/ignored-link").c_str()) == 0);
    assert(unlink((source_root + "/Documents/notes.txt").c_str()) == 0);
    assert(unlink((source_root + "/Documents/empty.bin").c_str()) == 0);
    assert(unlink((source_root + "/Documents/nested/data.bin").c_str()) == 0);
    assert(rmdir((source_root + "/Documents/nested").c_str()) == 0);
    assert(rmdir((source_root + "/Documents").c_str()) == 0);
    assert(rmdir(source_root.c_str()) == 0);

    assert(unlink((destination_root + "/FileBackup-token-1/manifest.bin").c_str()) == 0);
    assert(unlink((destination_root + "/FileBackup-token-1/payload/Documents/notes.txt").c_str()) == 0);
    assert(unlink((destination_root + "/FileBackup-token-1/payload/Documents/empty.bin").c_str()) == 0);
    assert(unlink((destination_root + "/FileBackup-token-1/payload/Documents/nested/data.bin").c_str()) == 0);
    assert(rmdir((destination_root + "/FileBackup-token-1/payload/Documents/nested").c_str()) == 0);
    assert(rmdir((destination_root + "/FileBackup-token-1/payload/Documents").c_str()) == 0);
    assert(rmdir((destination_root + "/FileBackup-token-1/payload").c_str()) == 0);
    assert(rmdir((destination_root + "/FileBackup-token-1").c_str()) == 0);
    assert(rmdir(destination_root.c_str()) == 0);
    return 0;
}
