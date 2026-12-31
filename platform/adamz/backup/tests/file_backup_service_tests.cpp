#include <cassert>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "adamz/backup/file_backup_service.h"

namespace {
using namespace adamz;
using Entry = backup::FileBackupEntry;
using Type = backup::FileBackupEntryType;
using Bytes = std::vector<std::uint8_t>;

class Source final : public backup::IFileBackupSource {
public:
    std::map<std::string, Entry> entries;
    std::map<std::string, Bytes> contents;
    std::map<std::string, std::vector<std::string>> children;
    std::map<std::string, int> reads;
    std::map<std::string, int> stats;
    std::map<std::string, int> mutate_on_stat;

    core::Result<Entry> Stat(const std::string& id) override {
        auto it = entries.find(id);
        if (it == entries.end()) return core::Result<Entry>::Failure(
            {core::ErrorCode::kTargetNotFound, "missing", "", false, false});
        const int call = ++stats[id];
        const auto mutation = mutate_on_stat.find(id);
        if (mutation != mutate_on_stat.end() && mutation->second == call)
            ++it->second.modified_time_ns;
        return core::Result<Entry>::Success(it->second);
    }
    core::Result<std::vector<Entry>> ListChildren(
        const std::string& id, const std::string& token, std::string* next) override {
        if (!token.empty() || !next || !children.count(id)) return
            core::Result<std::vector<Entry>>::Failure(
                {core::ErrorCode::kInvalidArgument, "bad page", "", false, false});
        *next = {};
        std::vector<Entry> result;
        for (const auto& child : children[id]) result.push_back(entries.at(child));
        return core::Result<std::vector<Entry>>::Success(std::move(result));
    }
    core::Result<Bytes> Read(const std::string& id, std::uint64_t offset,
                             std::uint32_t length) override {
        ++reads[id];
        const auto& bytes = contents.at(id);
        if (offset > bytes.size() || length > bytes.size() - offset) return
            core::Result<Bytes>::Failure({core::ErrorCode::kIoFailure, "range", "", false, false});
        return core::Result<Bytes>::Success(Bytes(
            bytes.begin() + static_cast<std::ptrdiff_t>(offset),
            bytes.begin() + static_cast<std::ptrdiff_t>(offset + length)));
    }
};

class Digest final : public backup::IBackupDigestSession {
public:
    std::uint64_t value{1469598103934665603ULL};
    core::Result<bool> Update(const Bytes& bytes) override {
        for (auto b : bytes) { value ^= b; value *= 1099511628211ULL; }
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> Finish() override {
        std::string s(64, '0');
        for (int i = 0; i < 16; ++i) s[63-i] = "0123456789abcdef"[(value >> (i*4)) & 15];
        return core::Result<std::string>::Success(s);
    }
};
class Digests final : public backup::IBackupDigestProvider {
public:
    core::Result<std::unique_ptr<backup::IBackupDigestSession>> CreateSha256() override {
        std::unique_ptr<backup::IBackupDigestSession> p(new Digest());
        return core::Result<std::unique_ptr<backup::IBackupDigestSession>>::Success(std::move(p));
    }
};

class Approval final : public backup::IFileBackupApprovalGate {
public:
    bool accept{true};
    int calls{0};
    core::Result<bool> ConsumeApproval(const std::string&, const std::string&,
        const std::vector<std::string>&) override {
        ++calls;
        return core::Result<bool>::Success(accept);
    }
};

class Archive final : public backup::IFileBackupArchive {
public:
    bool aborted{false};
    bool committed{false};
    bool fail_write{false};
    bool fail_commit_after_publish{false};
    backup::FileBackupManifest manifest;
    std::map<std::string, Bytes> files;
    core::Result<std::string> Begin(const std::string&) override {
        return core::Result<std::string>::Success("txn");
    }
    core::Result<bool> AddEntry(const std::string&, const backup::FileBackupRecord&) override {
        return core::Result<bool>::Success(true);
    }
    core::Result<bool> WriteChunk(const std::string&, const std::string& path,
        std::uint64_t offset, const Bytes& bytes) override {
        if (fail_write) return core::Result<bool>::Failure(
            {core::ErrorCode::kIoFailure, "write", "", false, false});
        auto& target = files[path];
        if (offset != target.size()) return core::Result<bool>::Failure(
            {core::ErrorCode::kIoFailure, "order", "", false, false});
        target.insert(target.end(), bytes.begin(), bytes.end());
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> Commit(const std::string&,
        const backup::FileBackupManifest& value) override {
        manifest = value;
        committed = true;
        if (fail_commit_after_publish) return core::Result<std::string>::Failure(
            {core::ErrorCode::kRecoveryRequired, "published but final sync failed",
             "fake-archive", false, true});
        return core::Result<std::string>::Success("backup");
    }
    core::Result<bool> Abort(const std::string&) override {
        aborted = true;
        files.clear();
        return core::Result<bool>::Success(true);
    }
};

void Configure(Source& source) {
    source.entries["root"] = {"root", "Documents", Type::kDirectory, 0, 0755, 10};
    source.entries["file"] = {"file", "notes.txt", Type::kRegularFile, 5, 0644, 11};
    source.entries["sub"] = {"sub", "nested", Type::kDirectory, 0, 0750, 12};
    source.entries["deep"] = {"deep", "data.bin", Type::kRegularFile, 3, 0600, 13};
    source.children["root"] = {"file", "sub"};
    source.children["sub"] = {"deep"};
    source.contents["file"] = {1, 2, 3, 4, 5};
    source.contents["deep"] = {9, 8, 7};
}
}  // namespace

int main() {
    Source source;
    Configure(source);
    Archive archive;
    Approval approval;
    Digests digests;
    backup::FileBackupService service(source, archive, approval, digests);
    auto created = service.Create("internal", {"root"}, "approved");
    assert(created.ok() && created.value() == "backup");
    assert(archive.committed && !archive.aborted);
    assert(archive.files["Documents/notes.txt"] == source.contents["file"]);
    assert(archive.files["Documents/nested/data.bin"] == source.contents["deep"]);
    assert(archive.manifest.entries.size() == 4);
    assert(archive.manifest.total_bytes == 8);

    Source changed;
    Configure(changed);
    Archive failed_archive;
    failed_archive.fail_write = true;
    Approval accepted;
    backup::FileBackupService failed_service(changed, failed_archive, accepted, digests);
    auto failed = failed_service.Create("internal", {"root"}, "approved");
    assert(!failed.ok() && failed_archive.aborted && !failed_archive.committed);

    // A recovery-required Commit result can mean the archive was already
    // atomically published. The service must surface that state and must not
    // issue Abort against a transaction that may no longer exist.
    Source post_publish_source;
    Configure(post_publish_source);
    Archive post_publish_archive;
    post_publish_archive.fail_commit_after_publish = true;
    Approval post_publish_approval;
    backup::FileBackupService post_publish_service(
        post_publish_source, post_publish_archive, post_publish_approval, digests);
    auto post_publish = post_publish_service.Create("internal", {"root"}, "approved");
    assert(!post_publish.ok());
    assert(post_publish.error().code == core::ErrorCode::kRecoveryRequired);
    assert(post_publish.error().partial_state_possible);
    assert(post_publish_archive.committed && !post_publish_archive.aborted);

    Source unsafe;
    Configure(unsafe);
    unsafe.entries["file"].name = "../escape";
    Archive unsafe_archive;
    Approval unsafe_approval;
    backup::FileBackupService unsafe_service(unsafe, unsafe_archive, unsafe_approval, digests);
    auto rejected = unsafe_service.Create("internal", {"root"}, "approved");
    assert(!rejected.ok() && unsafe_archive.aborted);

    // Empty files do not issue Read(), but their metadata must still be
    // revalidated immediately before the manifest entry is staged.
    Source empty_changed;
    empty_changed.entries["empty"] = {
        "empty", "empty.txt", Type::kRegularFile, 0, 0600, 20};
    empty_changed.contents["empty"] = {};
    empty_changed.mutate_on_stat["empty"] = 4;
    Archive empty_archive;
    Approval empty_approval;
    backup::FileBackupService empty_service(
        empty_changed, empty_archive, empty_approval, digests);
    auto empty_rejected = empty_service.Create("internal", {"empty"}, "approved");
    assert(!empty_rejected.ok() && empty_archive.aborted && !empty_archive.committed);
    return 0;
}
