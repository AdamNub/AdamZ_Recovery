#include <cassert>
#include <cstdint>
#include <iomanip>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "adamz/backup/transactional_partition_restore_service.h"

namespace {
using namespace adamz;
using Bytes = std::vector<std::uint8_t>;

class Source final : public backup::IBackupPartitionSource {
public:
    backup::BackupDeviceSnapshot snapshot;
    core::Result<backup::BackupDeviceSnapshot> Snapshot() override {
        return core::Result<backup::BackupDeviceSnapshot>::Success(snapshot);
    }
    core::Result<Bytes> Read(const std::string&, std::uint64_t,
                             std::uint64_t, std::uint32_t) override {
        return core::Result<Bytes>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "not used", {}, false, false});
    }
};

class Digest final : public backup::IBackupDigestSession {
public:
    std::uint64_t value{1469598103934665603ULL};
    core::Result<bool> Update(const Bytes& bytes) override {
        for (auto byte : bytes) { value ^= byte; value *= 1099511628211ULL; }
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> Finish() override {
        std::ostringstream out;
        out << std::hex << std::setfill('0') << std::setw(16) << value;
        const auto part = out.str();
        return core::Result<std::string>::Success(part + part + part + part);
    }
};
class Digests final : public backup::IBackupDigestProvider {
public:
    core::Result<std::unique_ptr<backup::IBackupDigestSession>> CreateSha256() override {
        std::unique_ptr<backup::IBackupDigestSession> session(new Digest());
        return core::Result<std::unique_ptr<backup::IBackupDigestSession>>::Success(
            std::move(session));
    }
};

class Archive final : public backup::IBackupArchiveStore {
public:
    Bytes bytes{1, 2, 3, 4};
    backup::BackupManifest manifest;
    int read_calls{0};
    core::Result<std::string> Begin(const std::string&, const std::string&,
                                    std::uint64_t) override {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "not used", {}, false, false});
    }
    core::Result<bool> WriteChunk(const std::string&, const std::string&,
                                  std::uint64_t, const Bytes&) override {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "not used", {}, false, false});
    }
    core::Result<std::string> Commit(const std::string&,
                                    const backup::BackupManifest&) override {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "not used", {}, false, false});
    }
    core::Result<bool> Abort(const std::string&) override {
        return core::Result<bool>::Success(true);
    }
    core::Result<backup::BackupManifest> LoadManifest(const std::string&) override {
        return core::Result<backup::BackupManifest>::Success(manifest);
    }
    core::Result<Bytes> ReadChunk(const std::string&, const std::string&,
                                  std::uint64_t offset, std::uint32_t length) override {
        ++read_calls;
        if (offset > bytes.size() || length > bytes.size() - offset) {
            return core::Result<Bytes>::Failure(
                {core::ErrorCode::kIntegrityFailure, "range", {}, false, false});
        }
        return core::Result<Bytes>::Success(Bytes(
            bytes.begin() + static_cast<std::ptrdiff_t>(offset),
            bytes.begin() + static_cast<std::ptrdiff_t>(offset + length)));
    }
};

class Writer final : public backup::ITransactionalPartitionWriter {
public:
    bool fail_write{false};
    bool began{false};
    bool committed{false};
    bool aborted{false};
    bool invalid_reference{false};
    bool empty_reference{false};
    bool abort_succeeds{true};
    bool throw_begin{false};
    bool throw_write{false};
    bool throw_abort{false};
    bool throw_commit{false};
    bool fail_commit_partial{false};
    bool fail_commit_clean{false};
    bool recovery_clean{true};
    bool fail_recovery{false};
    bool throw_recovery{false};
    int recovery_calls{0};
    Bytes staged;
    core::Result<bool> RecoverPendingTransactions(
        const backup::BackupDeviceSnapshot&) override {
        ++recovery_calls;
        if (throw_recovery) throw std::runtime_error("recovery exception");
        if (fail_recovery) return core::Result<bool>::Failure(
            {core::ErrorCode::kIoFailure, "recovery io failure", {}, false, false});
        return core::Result<bool>::Success(recovery_clean);
    }
    core::Result<std::string> BeginRestore(
        const backup::BackupDeviceSnapshot&,
        const std::vector<std::string>& selected) override {
        began = true;
        if (throw_begin) throw std::runtime_error("begin exception");
        assert(selected.size() == 1 && selected.front() == "boot");
        return core::Result<std::string>::Success(
            empty_reference ? std::string{} :
            (invalid_reference ? std::string(513, 'x') : "restore-txn"));
    }
    core::Result<bool> WriteChunk(const std::string&, const std::string& name,
                                  std::uint64_t offset, const Bytes& chunk) override {
        if (throw_write) throw std::runtime_error("write exception");
        if (fail_write) return core::Result<bool>::Failure(
            {core::ErrorCode::kIoFailure, "write failed", {}, false, false});
        assert(name == "boot" && offset == staged.size());
        staged.insert(staged.end(), chunk.begin(), chunk.end());
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> CommitRestore(
        const std::string&, const std::string& hardware, std::uint64_t generation) override {
        assert(hardware == "generic-device" && generation == 7);
        if (throw_commit) throw std::runtime_error("commit exception");
        if (fail_commit_partial) return core::Result<std::string>::Failure(
            {core::ErrorCode::kIoFailure, "ambiguous commit io", {}, false, true});
        if (fail_commit_clean) return core::Result<std::string>::Failure(
            {core::ErrorCode::kIoFailure, "clean commit reject", {}, false, false});
        committed = true;
        return core::Result<std::string>::Success("restore-result");
    }
    core::Result<bool> AbortRestore(const std::string&) override {
        aborted = true;
        if (throw_abort) throw std::runtime_error("abort exception");
        if (!abort_succeeds) return core::Result<bool>::Failure(
            {core::ErrorCode::kIoFailure, "abort failed", {}, false, true});
        staged.clear();
        return core::Result<bool>::Success(true);
    }
};

class Approvals final : public backup::IBackupRestoreApprovalGate {
public:
    bool accept{true};
    int calls{0};
    core::Result<bool> ConsumeRestoreApproval(
        const std::string& authorization, const std::string& backup,
        const std::string& hardware, std::uint64_t generation,
        const std::vector<std::string>& selected) override {
        ++calls;
        assert(backup == "archive-1" && hardware == "generic-device" &&
               generation == 7 && selected.size() == 1 && selected.front() == "boot");
        return core::Result<bool>::Success(accept && authorization == "approved");
    }
};

void Configure(Source& source, Archive& archive) {
    source.snapshot.identity.hardware_id = "generic-device";
    source.snapshot.identity.verified = true;
    source.snapshot.catalog_generation = 7;
    source.snapshot.partitions = {{"boot", 4, "raw", false, false, "mapping-proof"}};
    archive.manifest.format_version = 1;
    archive.manifest.device_identity = "generic-device";
    archive.manifest.created_at_utc = "2026-12-31T07:00:00Z";
    archive.manifest.items = {{"boot", 4, ""}};
    Digest digest;
    assert(digest.Update(archive.bytes).ok());
    archive.manifest.items[0].content_digest = digest.Finish().value();
}
}  // namespace

int main() {
    Source source;
    Archive archive;
    Configure(source, archive);
    Digests digests;
    Writer writer;
    Approvals approvals;
    backup::TransactionalPartitionRestoreService service(
        source, archive, digests, writer, approvals);

    auto restored = service.Restore("archive-1", {"boot"}, "approved");
    assert(restored.ok() && restored.value() == "restore-result");
    assert(writer.began && writer.committed && !writer.aborted);
    assert(writer.recovery_calls == 1);
    assert(writer.staged == archive.bytes);

    // An unresolved durable transaction blocks admission before archive
    // reads and, critically, before consuming the one-time approval.
    Writer unresolved_writer;
    unresolved_writer.recovery_clean = false;
    Approvals unresolved_approval;
    Archive unresolved_archive;
    Configure(source, unresolved_archive);
    backup::TransactionalPartitionRestoreService unresolved_service(
        source, unresolved_archive, digests, unresolved_writer, unresolved_approval);
    auto unresolved = unresolved_service.Restore("archive-1", {"boot"}, "approved");
    assert(!unresolved.ok() && unresolved.error().code == core::ErrorCode::kRecoveryRequired &&
           unresolved_writer.recovery_calls == 1 && !unresolved_writer.began &&
           unresolved_archive.read_calls == 0 && unresolved_approval.calls == 0);

    // Startup reconciliation errors and exceptions must also fail closed
    // before reading the archive, consuming approval, or beginning writes.
    Writer fail_recovery_writer;
    fail_recovery_writer.fail_recovery = true;
    Approvals fail_recovery_approval;
    Archive fail_recovery_archive;
    Configure(source, fail_recovery_archive);
    backup::TransactionalPartitionRestoreService fail_recovery_service(
        source, fail_recovery_archive, digests, fail_recovery_writer, fail_recovery_approval);
    auto fail_recovery = fail_recovery_service.Restore("archive-1", {"boot"}, "approved");
    assert(!fail_recovery.ok() && fail_recovery.error().code == core::ErrorCode::kIoFailure &&
           fail_recovery_writer.recovery_calls == 1 && !fail_recovery_writer.began &&
           fail_recovery_archive.read_calls == 0 && fail_recovery_approval.calls == 0);

    Writer throw_recovery_writer;
    throw_recovery_writer.throw_recovery = true;
    Approvals throw_recovery_approval;
    Archive throw_recovery_archive;
    Configure(source, throw_recovery_archive);
    backup::TransactionalPartitionRestoreService throw_recovery_service(
        source, throw_recovery_archive, digests, throw_recovery_writer, throw_recovery_approval);
    auto throw_recovery = throw_recovery_service.Restore("archive-1", {"boot"}, "approved");
    assert(!throw_recovery.ok() && throw_recovery.error().code == core::ErrorCode::kInternalError &&
           throw_recovery_writer.recovery_calls == 1 && !throw_recovery_writer.began &&
           throw_recovery_archive.read_calls == 0 && throw_recovery_approval.calls == 0);

    // Target-size preflight must reject the request before reading even
    // one byte from the archive or consuming approval.
    Source mismatched_source = source;
    mismatched_source.snapshot.partitions[0].size_bytes = 8;
    Archive unread_archive;
    Configure(source, unread_archive);
    Writer unread_writer;
    Approvals unread_approval;
    backup::TransactionalPartitionRestoreService unread_service(
        mismatched_source, unread_archive, digests, unread_writer, unread_approval);
    auto preflight_rejected = unread_service.Restore("archive-1", {"boot"}, "approved");
    assert(!preflight_rejected.ok() && unread_archive.read_calls == 0 &&
           unread_approval.calls == 0 && !unread_writer.began);

    Writer denied_writer;
    Approvals denied;
    denied.accept = false;
    backup::TransactionalPartitionRestoreService denied_service(
        source, archive, digests, denied_writer, denied);
    auto rejected = denied_service.Restore("archive-1", {"boot"}, "wrong");
    assert(!rejected.ok() && !denied_writer.began && !denied_writer.committed);

    Writer failing_writer;
    failing_writer.fail_write = true;
    Approvals accepted;
    backup::TransactionalPartitionRestoreService failing_service(
        source, archive, digests, failing_writer, accepted);
    auto failed = failing_service.Restore("archive-1", {"boot"}, "approved");
    assert(!failed.ok() && failing_writer.began && failing_writer.aborted &&
           !failing_writer.committed);

    Writer malformed_writer;
    malformed_writer.invalid_reference = true;
    Approvals malformed_approval;
    backup::TransactionalPartitionRestoreService malformed_service(
        source, archive, digests, malformed_writer, malformed_approval);
    auto malformed = malformed_service.Restore("archive-1", {"boot"}, "approved");
    assert(!malformed.ok() && malformed_writer.began &&
           !malformed_writer.aborted && !malformed_writer.committed &&
           malformed.error().code == core::ErrorCode::kRecoveryRequired);

    Writer empty_reference_writer;
    empty_reference_writer.empty_reference = true;
    Approvals empty_reference_approval;
    backup::TransactionalPartitionRestoreService empty_reference_service(
        source, archive, digests, empty_reference_writer, empty_reference_approval);
    auto empty_reference = empty_reference_service.Restore(
        "archive-1", {"boot"}, "approved");
    assert(!empty_reference.ok() && empty_reference_writer.began &&
           !empty_reference_writer.aborted &&
           empty_reference.error().code == core::ErrorCode::kRecoveryRequired);

    Writer uncleanable_writer;
    uncleanable_writer.invalid_reference = true;
    uncleanable_writer.abort_succeeds = false;
    Approvals uncleanable_approval;
    backup::TransactionalPartitionRestoreService uncleanable_service(
        source, archive, digests, uncleanable_writer, uncleanable_approval);
    auto uncleanable = uncleanable_service.Restore(
        "archive-1", {"boot"}, "approved");
    assert(!uncleanable.ok() && !uncleanable_writer.aborted &&
           uncleanable.error().code == core::ErrorCode::kRecoveryRequired);

    Writer begin_throw_writer;
    begin_throw_writer.throw_begin = true;
    Approvals begin_throw_approval;
    backup::TransactionalPartitionRestoreService begin_throw_service(
        source, archive, digests, begin_throw_writer, begin_throw_approval);
    auto begin_throw = begin_throw_service.Restore("archive-1", {"boot"}, "approved");
    assert(!begin_throw.ok() && begin_throw.error().code == core::ErrorCode::kInternalError &&
           begin_throw_writer.began && !begin_throw_writer.aborted);

    Writer write_throw_writer;
    write_throw_writer.throw_write = true;
    Approvals write_throw_approval;
    backup::TransactionalPartitionRestoreService write_throw_service(
        source, archive, digests, write_throw_writer, write_throw_approval);
    auto write_throw = write_throw_service.Restore("archive-1", {"boot"}, "approved");
    assert(!write_throw.ok() && write_throw_writer.aborted &&
           write_throw.error().code == core::ErrorCode::kInternalError);

    Writer abort_throw_writer;
    abort_throw_writer.throw_write = true;
    abort_throw_writer.throw_abort = true;
    Approvals abort_throw_approval;
    backup::TransactionalPartitionRestoreService abort_throw_service(
        source, archive, digests, abort_throw_writer, abort_throw_approval);
    auto abort_throw = abort_throw_service.Restore("archive-1", {"boot"}, "approved");
    assert(!abort_throw.ok() && abort_throw_writer.aborted &&
           abort_throw.error().code == core::ErrorCode::kRecoveryRequired);

    Writer commit_throw_writer;
    commit_throw_writer.throw_commit = true;
    Approvals commit_throw_approval;
    backup::TransactionalPartitionRestoreService commit_throw_service(
        source, archive, digests, commit_throw_writer, commit_throw_approval);
    auto commit_throw = commit_throw_service.Restore("archive-1", {"boot"}, "approved");
    assert(!commit_throw.ok() && !commit_throw_writer.aborted &&
           commit_throw.error().code == core::ErrorCode::kRecoveryRequired);

    // An ambiguous/partial commit failure must never trigger AbortRestore();
    // a clean non-partial commit failure must still abort staged state.
    Writer partial_commit_writer;
    partial_commit_writer.fail_commit_partial = true;
    Approvals partial_commit_approval;
    backup::TransactionalPartitionRestoreService partial_commit_service(
        source, archive, digests, partial_commit_writer, partial_commit_approval);
    auto partial_commit = partial_commit_service.Restore("archive-1", {"boot"}, "approved");
    assert(!partial_commit.ok() && !partial_commit_writer.aborted &&
           partial_commit.error().code == core::ErrorCode::kRecoveryRequired &&
           partial_commit.error().partial_state_possible);

    Writer clean_commit_fail_writer;
    clean_commit_fail_writer.fail_commit_clean = true;
    Approvals clean_commit_fail_approval;
    backup::TransactionalPartitionRestoreService clean_commit_fail_service(
        source, archive, digests, clean_commit_fail_writer, clean_commit_fail_approval);
    auto clean_commit_fail = clean_commit_fail_service.Restore("archive-1", {"boot"}, "approved");
    assert(!clean_commit_fail.ok() && clean_commit_fail_writer.aborted &&
           clean_commit_fail.error().code == core::ErrorCode::kIoFailure);

    Archive corrupt_archive;
    Configure(source, corrupt_archive);
    corrupt_archive.bytes[0] ^= 0xff;
    Writer untouched_writer;
    Approvals untouched_approval;
    backup::TransactionalPartitionRestoreService corrupt_service(
        source, corrupt_archive, digests, untouched_writer, untouched_approval);
    auto corrupt = corrupt_service.Restore("archive-1", {"boot"}, "approved");
    assert(!corrupt.ok() && !untouched_writer.began && untouched_approval.calls == 0);
    return 0;
}
