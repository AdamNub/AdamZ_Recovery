#include <cassert>
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <map>
#include <string>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include "adamz/backup/posix_backup_archive_store.h"

namespace {
using namespace adamz;

class FakeLocations final : public backup::IBackupArchiveLocationProvider {
public:
    explicit FakeLocations(std::string root) : root_(std::move(root)) {}

    core::Result<int> OpenDestinationDirectory(const std::string& reference) override {
        if (throw_open) throw std::runtime_error("injected destination-open failure");
        if (reference != "destination-1") {
            return core::Result<int>::Failure(
                {core::ErrorCode::kPolicyDenied, "unknown destination", "", false, false});
        }
        const int fd = open(root_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0) return core::Result<int>::Failure(
            {core::ErrorCode::kIoFailure, "open destination failed", "", true, false});
        return core::Result<int>::Success(fd);
    }

    core::Result<int> OpenBackupDirectory(const std::string& reference) override {
        const auto found = archives_.find(reference);
        if (found == archives_.end()) {
            return core::Result<int>::Failure(
                {core::ErrorCode::kTargetNotFound, "unknown backup", "", false, false});
        }
        const int root = open(root_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (root < 0) return core::Result<int>::Failure(
            {core::ErrorCode::kIoFailure, "open root failed", "", true, false});
        const int directory = openat(root, found->second.c_str(),
            O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        close(root);
        if (directory < 0) return core::Result<int>::Failure(
            {core::ErrorCode::kIoFailure, "open archive failed", "", true, false});
        return core::Result<int>::Success(directory);
    }

    core::Result<std::string> MakeBackupReference(
        const std::string& destination, const std::string& archive_name) override {
        if (throw_reference) throw std::runtime_error("injected backup-reference failure");
        if (destination != "destination-1") {
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kPolicyDenied, "bad destination", "", false, false});
        }
        archives_["backup-1"] = archive_name;
        return core::Result<std::string>::Success("backup-1");
    }

    bool throw_open{false};
    bool throw_reference{false};

private:
    std::string root_;
    std::map<std::string, std::string> archives_;
};

class FakeDigestSession final : public backup::IBackupDigestSession {
public:
    explicit FakeDigestSession(bool mismatch) : mismatch_(mismatch) {}
    core::Result<bool> Update(const std::vector<std::uint8_t>&) override {
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> Finish() override {
        return core::Result<std::string>::Success(
            std::string(64, mismatch_ ? 'b' : 'a'));
    }
private:
    bool mismatch_{false};
};

class FakeDigests final : public backup::IBackupDigestProvider {
public:
    core::Result<std::unique_ptr<backup::IBackupDigestSession>> CreateSha256() override {
        std::unique_ptr<backup::IBackupDigestSession> session(
            new FakeDigestSession(mismatch));
        return core::Result<std::unique_ptr<backup::IBackupDigestSession>>::Success(
            std::move(session));
    }
    bool mismatch{false};
};

class FakeTokens final : public backup::IBackupArchiveTokenProvider {
public:
    core::Result<std::string> GenerateToken() override {
        if (throw_next) {
            throw_next = false;
            throw std::runtime_error("injected token-provider failure");
        }
        ++next_;
        return core::Result<std::string>::Success(
            next_ < 10 ? "token-00" + std::to_string(next_)
                       : "token-0" + std::to_string(next_));
    }
    bool throw_next{false};
private:
    int next_{0};
};
}  // namespace

int main() {
    std::string path = "/tmp/adamz-archive-test-XXXXXX";
    std::vector<char> writable(path.begin(), path.end());
    writable.push_back('\0');
    const char* root = mkdtemp(writable.data());
    assert(root != nullptr);

    FakeLocations locations(root);
    FakeTokens tokens;
    FakeDigests digests;
    backup::PosixBackupArchiveStore archive(locations, tokens, digests);

    auto transaction = archive.Begin("destination-1", "realme-rmx3085", 42);
    assert(transaction.ok());
    const std::vector<std::uint8_t> first{0, 1, 2, 3};
    const std::vector<std::uint8_t> second{4, 5, 6, 7, 8, 9};
    assert(archive.WriteChunk(transaction.value(), "boot", 0, first).ok());
    assert(archive.WriteChunk(transaction.value(), "boot", 4, second).ok());
    assert(!archive.WriteChunk(transaction.value(), "../boot", 0, first).ok());
    assert(!archive.WriteChunk(transaction.value(), "boot", 3, second).ok());

    backup::BackupManifest manifest;
    manifest.device_identity = "realme-rmx3085";
    manifest.created_at_utc = "2026-12-29T08:00:00Z";
    manifest.items.push_back({"boot", 10, std::string(64, 'a')});
    auto invalid_calendar_manifest = manifest;
    invalid_calendar_manifest.created_at_utc = "2026-02-29T08:00:00Z";
    assert(!archive.Commit(transaction.value(), invalid_calendar_manifest).ok());
    auto committed = archive.Commit(transaction.value(), manifest);
    assert(committed.ok());
    assert(committed.value() == "backup-1");

    auto loaded = archive.LoadManifest("backup-1");
    assert(loaded.ok());
    assert(loaded.value().device_identity == "realme-rmx3085");
    assert(loaded.value().items.size() == 1);
    assert(loaded.value().items[0].logical_partition == "boot");

    auto chunk = archive.ReadChunk("backup-1", "boot", 3, 5);
    assert(chunk.ok());
    assert((chunk.value() == std::vector<std::uint8_t>{3, 4, 5, 6, 7}));
    assert(!archive.ReadChunk("backup-1", "../boot", 0, 1).ok());
    assert(!archive.ReadChunk("backup-1", "boot", 9, 5).ok());

    auto abort_transaction = archive.Begin("destination-1", "realme-rmx3085", 42);
    assert(abort_transaction.ok());
    assert(archive.WriteChunk(abort_transaction.value(), "cache", 0, first).ok());
    auto aborted = archive.Abort(abort_transaction.value());
    assert(aborted.ok() && aborted.value());

    auto symlink_transaction = archive.Begin("destination-1", "realme-rmx3085", 42);
    assert(symlink_transaction.ok());
    const int root_fd = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    assert(root_fd >= 0);
    const int stage_fd = openat(root_fd, ".adamz-tmp-token-004",
        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    assert(stage_fd >= 0);
    assert(symlinkat("/etc/passwd", stage_fd, "evil") == 0);
    close(stage_fd);
    assert(!archive.WriteChunk(symlink_transaction.value(), "evil", 0, first).ok());
    auto symlink_aborted = archive.Abort(symlink_transaction.value());
    assert(symlink_aborted.ok() && symlink_aborted.value());

    struct stat info {};
    assert(fstatat(root_fd, ".adamz-tmp-token-003", &info, AT_SYMLINK_NOFOLLOW) != 0);
    assert(fstatat(root_fd, ".adamz-tmp-token-004", &info, AT_SYMLINK_NOFOLLOW) != 0);

    assert(mkdirat(root_fd, ".adamz-tmp-stale123", 0700) == 0);
    const int stale_fd = openat(root_fd, ".adamz-tmp-stale123",
        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    assert(stale_fd >= 0);
    const int orphan_fd = openat(stale_fd, "orphan",
        O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    assert(orphan_fd >= 0);
    const char orphan_bytes[] = "partial";
    assert(write(orphan_fd, orphan_bytes, sizeof(orphan_bytes)) ==
           static_cast<ssize_t>(sizeof(orphan_bytes)));
    close(orphan_fd);
    assert(symlinkat("/etc/passwd", stale_fd, "orphan-link") == 0);
    close(stale_fd);
    auto recovered = archive.RecoverStaleTransactions("destination-1");
    assert(!recovered.ok());
    assert(recovered.error().code == core::ErrorCode::kRecoveryRequired);
    assert(fstatat(root_fd, ".adamz-tmp-stale123", &info, AT_SYMLINK_NOFOLLOW) == 0);
    assert(S_ISDIR(info.st_mode));
    struct stat link_info {};
    assert(fstatat(root_fd, ".adamz-tmp-stale123/orphan-link",
                   &link_info, AT_SYMLINK_NOFOLLOW) == 0);
    assert(S_ISLNK(link_info.st_mode));
    // The uncertain stage is preserved for explicit/manual reconciliation.
    assert(unlinkat(root_fd, ".adamz-tmp-stale123/orphan-link", 0) == 0);
    assert(unlinkat(root_fd, ".adamz-tmp-stale123/orphan", 0) == 0);
    assert(unlinkat(root_fd, ".adamz-tmp-stale123", AT_REMOVEDIR) == 0);
    assert(fsync(root_fd) == 0);
    auto recovered_after_manual_cleanup =
        archive.RecoverStaleTransactions("destination-1");
    assert(recovered_after_manual_cleanup.ok() &&
           recovered_after_manual_cleanup.value() == 0);

    auto active_transaction = archive.Begin("destination-1", "realme-rmx3085", 42);
    assert(active_transaction.ok());
    auto skipped_active = archive.RecoverStaleTransactions("destination-1");
    assert(skipped_active.ok() && skipped_active.value() == 0);
    auto active_aborted = archive.Abort(active_transaction.value());
    assert(active_aborted.ok() && active_aborted.value());
    assert(fstatat(root_fd, ".adamz-tmp-token-005", &info, AT_SYMLINK_NOFOLLOW) != 0);

    // A pre-existing archive name must never be replaced by publication.
    assert(mkdirat(root_fd, "backup-token-007", 0700) == 0);
    const int collision_fd = openat(root_fd, "backup-token-007",
        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    assert(collision_fd >= 0);
    const int sentinel_fd = openat(collision_fd, "keep",
        O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    assert(sentinel_fd >= 0);
    const char sentinel[] = "preserve-existing-archive";
    assert(write(sentinel_fd, sentinel, sizeof(sentinel)) ==
           static_cast<ssize_t>(sizeof(sentinel)));
    close(sentinel_fd);
    close(collision_fd);

    auto collision_transaction = archive.Begin("destination-1", "realme-rmx3085", 42);
    assert(collision_transaction.ok());  // token-006
    assert(archive.WriteChunk(collision_transaction.value(), "boot", 0, first).ok());
    backup::BackupManifest collision_manifest;
    collision_manifest.device_identity = "realme-rmx3085";
    collision_manifest.created_at_utc = "2026-12-29T08:00:00Z";
    collision_manifest.items.push_back({"boot", 4, std::string(64, 'a')});
    auto collision_commit = archive.Commit(collision_transaction.value(), collision_manifest);
    assert(!collision_commit.ok() &&
           collision_commit.error().code == core::ErrorCode::kPreconditionFailed);
    assert(fstatat(root_fd, "backup-token-007/keep", &info, AT_SYMLINK_NOFOLLOW) == 0);
    assert(S_ISREG(info.st_mode));
    assert(fstatat(root_fd, ".adamz-tmp-token-006", &info, AT_SYMLINK_NOFOLLOW) == 0);
    assert(S_ISDIR(info.st_mode));
    auto collision_abort = archive.Abort(collision_transaction.value());
    assert(collision_abort.ok() && collision_abort.value());
    assert(fstatat(root_fd, ".adamz-tmp-token-006", &info, AT_SYMLINK_NOFOLLOW) != 0);
    assert(unlinkat(root_fd, "backup-token-007/keep", 0) == 0);
    assert(unlinkat(root_fd, "backup-token-007", AT_REMOVEDIR) == 0);

    // A staged partition with an external hard-link must not be published.
    auto hardlink_transaction = archive.Begin("destination-1", "realme-rmx3085", 42);
    assert(hardlink_transaction.ok());  // token-008
    assert(archive.WriteChunk(hardlink_transaction.value(), "boot", 0, first).ok());
    const int hardlink_stage = openat(root_fd, ".adamz-tmp-token-008",
        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    assert(hardlink_stage >= 0);
    assert(linkat(hardlink_stage, "boot", root_fd, "outside-hardlink", 0) == 0);
    close(hardlink_stage);
    backup::BackupManifest hardlink_manifest;
    hardlink_manifest.device_identity = "realme-rmx3085";
    hardlink_manifest.created_at_utc = "2026-12-29T08:00:00Z";
    hardlink_manifest.items.push_back({"boot", 4, std::string(64, 'a')});
    auto hardlink_commit = archive.Commit(hardlink_transaction.value(), hardlink_manifest);
    assert(!hardlink_commit.ok() &&
           hardlink_commit.error().code == core::ErrorCode::kIntegrityFailure);
    assert(unlinkat(root_fd, "outside-hardlink", 0) == 0);
    assert(archive.Abort(hardlink_transaction.value()).ok());

    // A FIFO masquerading as a manifest-listed partition must be rejected
    // without blocking while the archive validates staged entries.
    auto fifo_transaction = archive.Begin("destination-1", "realme-rmx3085", 42);
    assert(fifo_transaction.ok());  // token-009
    const int fifo_stage = openat(root_fd, ".adamz-tmp-token-009",
        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    assert(fifo_stage >= 0);
    assert(mkfifoat(fifo_stage, "boot", 0600) == 0);
    close(fifo_stage);
    backup::BackupManifest fifo_manifest;
    fifo_manifest.device_identity = "realme-rmx3085";
    fifo_manifest.created_at_utc = "2026-12-29T08:00:00Z";
    fifo_manifest.items.push_back({"boot", 4, std::string(64, 'a')});
    auto fifo_commit = archive.Commit(fifo_transaction.value(), fifo_manifest);
    assert(!fifo_commit.ok() &&
           fifo_commit.error().code == core::ErrorCode::kIntegrityFailure);
    assert(archive.Abort(fifo_transaction.value()).ok());

    // A digest mismatch must prevent publication and leave the transaction
    // available for explicit abort.
    auto digest_transaction = archive.Begin("destination-1", "realme-rmx3085", 42);
    assert(digest_transaction.ok());  // token-010
    assert(archive.WriteChunk(digest_transaction.value(), "boot", 0, first).ok());
    backup::BackupManifest digest_manifest;
    digest_manifest.device_identity = "realme-rmx3085";
    digest_manifest.created_at_utc = "2026-12-29T08:00:00Z";
    digest_manifest.items.push_back({"boot", 4, std::string(64, 'a')});
    digests.mismatch = true;
    auto digest_commit = archive.Commit(digest_transaction.value(), digest_manifest);
    assert(!digest_commit.ok() &&
           digest_commit.error().code == core::ErrorCode::kIntegrityFailure);
    digests.mismatch = false;
    assert(archive.Abort(digest_transaction.value()).ok());

    close(root_fd);
    std::filesystem::remove_all(root);

    // Provider exceptions must be converted into typed failures at the
    // archive boundary; a partially written transaction must remain abortable.
    std::string exception_path = "/tmp/adamz-archive-exception-XXXXXX";
    std::vector<char> exception_writable(exception_path.begin(), exception_path.end());
    exception_writable.push_back('\0');
    const char* exception_root = mkdtemp(exception_writable.data());
    assert(exception_root != nullptr);
    FakeLocations exception_locations(exception_root);
    FakeTokens exception_tokens;
    FakeDigests exception_digests;
    backup::PosixBackupArchiveStore exception_archive(
        exception_locations, exception_tokens, exception_digests);

    exception_tokens.throw_next = true;
    auto token_exception = exception_archive.Begin("destination-1", "realme-rmx3085", 42);
    assert(!token_exception.ok() &&
           token_exception.error().code == core::ErrorCode::kInternalError);

    exception_locations.throw_open = true;
    auto begin_exception = exception_archive.Begin("destination-1", "realme-rmx3085", 42);
    assert(!begin_exception.ok());
    exception_locations.throw_open = false;

    auto exception_txn = exception_archive.Begin("destination-1", "realme-rmx3085", 42);
    assert(exception_txn.ok());
    exception_locations.throw_open = true;
    auto write_exception = exception_archive.WriteChunk(
        exception_txn.value(), "boot", 0, first);
    assert(!write_exception.ok());
    exception_locations.throw_open = false;
    exception_locations.throw_open = true;
    auto abort_exception = exception_archive.Abort(exception_txn.value());
    assert(!abort_exception.ok() &&
           abort_exception.error().code == core::ErrorCode::kRecoveryRequired);
    exception_locations.throw_open = false;
    assert(exception_archive.Abort(exception_txn.value()).ok());

    auto token_commit_txn = exception_archive.Begin("destination-1", "realme-rmx3085", 42);
    assert(token_commit_txn.ok());
    assert(exception_archive.WriteChunk(token_commit_txn.value(), "boot", 0, first).ok());
    backup::BackupManifest token_commit_manifest;
    token_commit_manifest.device_identity = "realme-rmx3085";
    token_commit_manifest.created_at_utc = "2026-12-29T08:00:00Z";
    token_commit_manifest.items.push_back({"boot", 4, std::string(64, 'a')});
    exception_tokens.throw_next = true;
    auto token_commit_exception = exception_archive.Commit(
        token_commit_txn.value(), token_commit_manifest);
    assert(!token_commit_exception.ok() &&
           token_commit_exception.error().code == core::ErrorCode::kInternalError);
    assert(exception_archive.Abort(token_commit_txn.value()).ok());

    auto reference_txn = exception_archive.Begin("destination-1", "realme-rmx3085", 42);
    assert(reference_txn.ok());
    assert(exception_archive.WriteChunk(reference_txn.value(), "boot", 0, first).ok());
    backup::BackupManifest exception_manifest;
    exception_manifest.device_identity = "realme-rmx3085";
    exception_manifest.created_at_utc = "2026-12-29T08:00:00Z";
    exception_manifest.items.push_back({"boot", 4, std::string(64, 'a')});
    exception_locations.throw_reference = true;
    auto reference_exception = exception_archive.Commit(reference_txn.value(), exception_manifest);
    assert(!reference_exception.ok() &&
           reference_exception.error().code == core::ErrorCode::kRecoveryRequired);
    exception_locations.throw_reference = false;
    std::filesystem::remove_all(exception_root);
    return 0;
}
