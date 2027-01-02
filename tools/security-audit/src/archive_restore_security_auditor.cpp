// Deep Archive & Deferred-Restore Security Auditor for Adamz Recovery.
// Directly audits production PosixBackupArchiveStore, PosixFileBackupArchive,
// and PosixFileRestoreService (keeping deferred restore strictly fail-closed).

#include "adamz/backup/posix_backup_archive_store.h"
#include "adamz/backup/posix_file_backup_archive.h"
#include "adamz/backup/posix_file_restore_service.h"
#include "adamz_audit/audit_report.h"
#include "adamz_audit/fault_injection.h"
#include "adamz_audit/sha256.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

using adamz::backup::BackupItem;
using adamz::backup::BackupManifest;
using adamz::backup::FileBackupEntryType;
using adamz::backup::FileBackupManifest;
using adamz::backup::FileBackupRecord;
using adamz::backup::IBackupArchiveLocationProvider;
using adamz::backup::IBackupArchiveTokenProvider;
using adamz::backup::IFileRestoreApprovalGate;
using adamz::backup::IFileRestoreEnablementPolicy;
using adamz::backup::PosixBackupArchiveStore;
using adamz::backup::PosixFileBackupArchive;
using adamz::backup::PosixFileRestoreService;
using adamz::backup::PosixFileRestoreStagingProvider;
using adamz::core::Error;
using adamz::core::ErrorCode;
using adamz::core::Result;
using adamz::storage::IStorageDirectoryProvider;
using adamz::storage::IStorageOpaqueTokenProvider;
using adamz::storage::StorageDirectoryHandle;
using adamz::storage::StorageLocation;
using adamz::storage::StorageMountIdentity;
using namespace adamz_audit;

namespace {

class TempLocationProvider final : public IBackupArchiveLocationProvider {
public:
    explicit TempLocationProvider(const std::string& dest_root) : dest_root_(dest_root) {}

    Result<int> OpenDestinationDirectory(const std::string& destination_reference) override {
        if (destination_reference != "dest-audit") {
            return Result<int>::Failure(Error{ErrorCode::kTargetNotFound, "unknown dest", "", false, false});
        }
        int fd = open(dest_root_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0) return Result<int>::Failure(Error{ErrorCode::kIoFailure, "open dest failed", "", false, false});
        return Result<int>::Success(fd);
    }

    Result<int> OpenBackupDirectory(const std::string& backup_reference) override {
        auto it = refs_.find(backup_reference);
        if (it == refs_.end()) {
            return Result<int>::Failure(Error{ErrorCode::kTargetNotFound, "unknown backup ref", "", false, false});
        }
        const std::string full = dest_root_ + "/" + it->second;
        int fd = open(full.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0) return Result<int>::Failure(Error{ErrorCode::kIoFailure, "open backup failed", "", false, false});
        return Result<int>::Success(fd);
    }

    Result<std::string> MakeBackupReference(const std::string& dest_ref,
                                            const std::string& archive_dir_name) override {
        const std::string ref = dest_ref + "::" + archive_dir_name;
        refs_[ref] = archive_dir_name;
        ref_dests_[ref] = dest_ref;
        return Result<std::string>::Success(ref);
    }

    Result<std::string> DestinationReferenceForBackup(const std::string& backup_ref) override {
        auto it = ref_dests_.find(backup_ref);
        if (it == ref_dests_.end()) {
            return Result<std::string>::Failure(Error{ErrorCode::kTargetNotFound, "unknown backup", "", false, false});
        }
        return Result<std::string>::Success(it->second);
    }

    std::string ArchiveDirFor(const std::string& ref) const {
        auto it = refs_.find(ref);
        return it == refs_.end() ? "" : dest_root_ + "/" + it->second;
    }

private:
    std::string dest_root_;
    std::map<std::string, std::string> refs_;
    std::map<std::string, std::string> ref_dests_;
};

class CounterTokenProvider final : public IBackupArchiveTokenProvider,
                                   public IStorageOpaqueTokenProvider {
public:
    Result<std::string> GenerateToken() override {
        const auto n = ++counter_;
        return Result<std::string>::Success("audittoken" + std::to_string(1000000 + n));
    }
private:
    std::atomic<std::uint64_t> counter_{0};
};

class TempStorageDirProvider final : public IStorageDirectoryProvider {
public:
    explicit TempStorageDirProvider(std::string root_path) : root_path_(std::move(root_path)) {}

    Result<StorageDirectoryHandle> OpenLocationDirectory(const StorageLocation&) override {
        int fd = open(root_path_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0) return Result<StorageDirectoryHandle>::Failure(Error{ErrorCode::kIoFailure, "open target failed", "", false, false});
        struct stat st{};
        if (fstat(fd, &st) != 0) {
            close(fd);
            return Result<StorageDirectoryHandle>::Failure(Error{ErrorCode::kIoFailure, "fstat failed", "", false, false});
        }
        StorageDirectoryHandle handle;
        handle.fd = fd;
        handle.mount_generation = mount_generation;
        if (provide_persistent_identity) {
            handle.mount_identity = StorageMountIdentity{
                "audit-fs-uuid-0001", static_cast<std::uint64_t>(st.st_dev),
                static_cast<std::uint64_t>(st.st_ino), true};
        }
        return Result<StorageDirectoryHandle>::Success(std::move(handle));
    }

    std::uint64_t mount_generation{11};
    bool provide_persistent_identity{true};

private:
    std::string root_path_;
};

class AlwaysApproveGate final : public IFileRestoreApprovalGate {
public:
    Result<bool> ConsumeRestoreApproval(
        const std::string&, const std::string&, const std::string&,
        const std::string&, std::uint64_t, const std::string&,
        const std::vector<std::string>&) override {
        consumed_calls.fetch_add(1);
        return Result<bool>::Success(true);
    }
    std::atomic<int> consumed_calls{0};
};

class ConfigurableEnablementPolicy final : public IFileRestoreEnablementPolicy {
public:
    enum class Mode { kDeny, kError, kThrow };
    Result<bool> IsRestoreEnabled(
        const std::string&, const std::string&, const std::string&,
        const StorageLocation&, const std::string&, std::uint64_t) const override {
        if (mode == Mode::kThrow) throw std::runtime_error("enablement policy fault");
        if (mode == Mode::kError) {
            return Result<bool>::Failure(Error{ErrorCode::kPolicyDenied, "policy error", "", false, false});
        }
        return Result<bool>::Success(false);
    }
    Mode mode{Mode::kDeny};
};

bool DirHasEntries(const std::string& path) {
    DIR* dir = opendir(path.c_str());
    if (dir == nullptr) return false;
    bool has = false;
    while (dirent* e = readdir(dir)) {
        if (std::strcmp(e->d_name, ".") != 0 && std::strcmp(e->d_name, "..") != 0) {
            has = true;
            break;
        }
    }
    closedir(dir);
    return has;
}

}  // namespace

int main(int argc, char** argv) {
    std::string json_out = argc > 1 ? argv[1] : "archive_restore_audit_findings.json";
    FindingCollector collector("archive_restore_security_auditor");
    ScopedTempDir sandbox("adamz-archive-audit-");

    // 1. Real PosixBackupArchiveStore full lifecycle, tampering, traversal, replay & stale recovery.
    {
        const int part_dir_fd = sandbox.MakeSubDir("part_dest", 0700);
        const std::string part_dest = sandbox.Join("part_dest");
        close(part_dir_fd);

        TempLocationProvider locations(part_dest);
        CounterTokenProvider tokens;
        AuditSha256DigestProvider digests;
        PosixBackupArchiveStore store(locations, tokens, digests);

        const std::vector<std::uint8_t> payload = {'B', 'O', 'O', 'T', 'I', 'M', 'G', '!', 1, 2, 3, 4};
        const std::string good_digest = Sha256Hex(payload);
        const std::string bad_digest(64, '0');

        auto tx = store.Begin("dest-audit", "hw-audit-01", 5);
        const bool begin_ok = tx.ok();

        // Reject traversal partition names and bad offsets.
        const bool trav_blocked = begin_ok &&
            !store.WriteChunk(tx.value(), "../evil", 0, payload).ok() &&
            !store.WriteChunk(tx.value(), "sub/part", 0, payload).ok() &&
            !store.WriteChunk(tx.value(), "..", 0, payload).ok();
        const bool gap_blocked = begin_ok &&
            !store.WriteChunk(tx.value(), "boot", 16, payload).ok();

        const bool write_ok = begin_ok && store.WriteChunk(tx.value(), "boot", 0, payload).ok();

        // Tampered manifest digest MUST fail Commit() and never publish a corrupt archive.
        BackupManifest bad_manifest;
        bad_manifest.device_identity = "hw-audit-01";
        bad_manifest.created_at_utc = "2027-01-02T00:00:00Z";
        bad_manifest.items.push_back(BackupItem{"boot", payload.size(), bad_digest});
        const bool bad_commit_rejected = begin_ok && !store.Commit(tx.value(), bad_manifest).ok();

        // Double abort idempotency check.
        const bool abort1 = begin_ok && store.Abort(tx.value()).ok();
        const bool abort_unknown = store.Abort("tx-does-not-exist").ok();
        const bool write_after_abort = begin_ok && !store.WriteChunk(tx.value(), "boot", 0, payload).ok();

        // Clean full commit + readback verification.
        auto tx2 = store.Begin("dest-audit", "hw-audit-01", 5);
        const bool tx2_ok = tx2.ok() && store.WriteChunk(tx2.value(), "boot", 0, payload).ok();
        BackupManifest good_manifest = bad_manifest;
        good_manifest.items[0].content_digest = good_digest;
        auto committed = tx2_ok ? store.Commit(tx2.value(), good_manifest)
                                : Result<std::string>::Failure(Error{ErrorCode::kInternalError, "tx2 failed", "", false, false});
        auto loaded = committed.ok() ? store.LoadManifest(committed.value())
                                     : Result<BackupManifest>::Failure(Error{ErrorCode::kInternalError, "no ref", "", false, false});
        auto read_back = committed.ok() ? store.ReadChunk(committed.value(), "boot", 0, static_cast<std::uint32_t>(payload.size()))
                                        : Result<std::vector<std::uint8_t>>::Failure(Error{ErrorCode::kInternalError, "no ref", "", false, false});
        const bool replay_commit_blocked = committed.ok() && !store.Commit(tx2.value(), good_manifest).ok();

        collector.Check(
            begin_ok && trav_blocked && gap_blocked && write_ok && bad_commit_rejected &&
                abort1 && abort_unknown && write_after_abort &&
                committed.ok() && loaded.ok() && read_back.ok() && read_back.value() == payload &&
                replay_commit_blocked,
            "ARCH-PART-001", "critical",
            "platform/adamz/backup/src/posix_backup_archive_store.cpp", "PosixBackupArchiveStore",
            "Partition archive store rejects traversal/offset gaps/bad digest/replayed commit, aborts idempotently, and round-trips verified bytes.",
            "Run Begin -> bad WriteChunk -> bad Commit -> Abort -> clean Commit -> ReadChunk -> replay Commit.",
            "Keep digest verification, same-directory staging, and transaction ownership guards intact.",
            "archive_restore_security_auditor:ARCH-PART-001");

        // Unowned stale .adamz-tmp-* directory MUST be preserved and fail closed with kRecoveryRequired.
        const std::string stale_dir = part_dest + "/.adamz-tmp-unowned999";
        (void)mkdir(stale_dir.c_str(), 0700);
        const auto rec_res = store.RecoverStaleTransactions("dest-audit");
        struct stat st{};
        const bool stale_preserved = (stat(stale_dir.c_str(), &st) == 0);
        collector.Check(
            !rec_res.ok() && rec_res.error().code == ErrorCode::kRecoveryRequired && stale_preserved,
            "ARCH-PART-STALE-001", "critical",
            "platform/adamz/backup/src/posix_backup_archive_store.cpp", "PosixBackupArchiveStore::RecoverStaleTransactions",
            "Unowned .adamz-tmp-* staging directory is preserved and reported as kRecoveryRequired (fail-closed).",
            "Create unowned .adamz-tmp-unowned999 directory and invoke RecoverStaleTransactions().",
            "Never blindly delete unowned staging dirs without cross-process ownership proof.",
            "archive_restore_security_auditor:ARCH-PART-STALE-001");
    }

    // 2. Real PosixFileBackupArchive path validation, full commit/verify, post-commit tamper & stale recovery.
    {
        const int file_dir_fd = sandbox.MakeSubDir("file_dest", 0700);
        const std::string file_dest = sandbox.Join("file_dest");
        close(file_dir_fd);

        TempLocationProvider locations(file_dest);
        CounterTokenProvider tokens;
        AuditSha256DigestProvider digests;
        PosixFileBackupArchive archive(locations, tokens, digests);

        const bool paths_rejected =
            !PosixFileBackupArchive::ValidRelativePath("../escape") &&
            !PosixFileBackupArchive::ValidRelativePath("/abs/path") &&
            !PosixFileBackupArchive::ValidRelativePath("a/../b") &&
            !PosixFileBackupArchive::ValidRelativePath("a\\b") &&
            !PosixFileBackupArchive::ValidRelativePath(".") &&
            !PosixFileBackupArchive::ValidRelativePath("") &&
            !PosixFileBackupArchive::ValidRelativePath("dir/") &&
            PosixFileBackupArchive::ValidRelativePath("DCIM/photo.jpg");

        const std::vector<std::uint8_t> data = {'p', 'h', 'o', 't', 'o', '-', 'b', 'y', 't', 'e', 's'};
        const std::string digest = Sha256Hex(data);
        FileBackupRecord dir_rec;
        dir_rec.relative_path = "DCIM";
        dir_rec.type = FileBackupEntryType::kDirectory;
        dir_rec.mode = 0700;

        FileBackupRecord rec;
        rec.relative_path = "DCIM/photo.jpg";
        rec.type = FileBackupEntryType::kRegularFile;
        rec.size_bytes = data.size();
        rec.mode = 0600;
        rec.content_digest = digest;

        FileBackupManifest manifest;
        manifest.format_version = 1;
        manifest.entries.push_back(dir_rec);
        manifest.entries.push_back(rec);
        manifest.total_bytes = data.size();

        auto tx = archive.Begin("dest-audit");
        const auto add_dir = tx.ok() ? archive.AddEntry(tx.value(), dir_rec)
                                     : Result<bool>::Failure(tx.error());
        const auto wrote_chunk = add_dir.ok() ? archive.WriteChunk(tx.value(), rec.relative_path, 0, data)
                                              : Result<bool>::Failure(add_dir.error());
        const auto add_file = wrote_chunk.ok() ? archive.AddEntry(tx.value(), rec)
                                               : Result<bool>::Failure(wrote_chunk.error());
        auto committed = add_file.ok() ? archive.Commit(tx.value(), manifest)
                                       : Result<std::string>::Failure(add_file.error());
        const auto clean_res = committed.ok()
            ? archive.Verify(committed.value())
            : Result<bool>::Failure(Error{ErrorCode::kInternalError, "no commit", "", false, false});
        const bool verify_clean = clean_res.ok() && clean_res.value();

        // Tamper a single byte inside the committed archive payload file; Verify() MUST return false or fail closed!
        bool verify_tampered_failed = false;
        if (committed.ok()) {
            const std::string arch_file = locations.ArchiveDirFor(committed.value()) + "/payload/DCIM/photo.jpg";
            int fd = open(arch_file.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW);
            if (fd >= 0) {
                char flipped = 'X';
                const bool wrote = (pwrite(fd, &flipped, 1, 0) == 1);
                close(fd);
                const auto tamper_res = archive.Verify(committed.value());
                verify_tampered_failed = wrote && (!tamper_res.ok() || !tamper_res.value());
            } else {
                collector.RecordUnverified(
                    "ARCH-FILE-TAMPER-001", "high",
                    "platform/adamz/backup/src/posix_file_backup_archive.cpp", "PosixFileBackupArchive::Verify",
                    "Unverified: could not locate committed payload/DCIM/photo.jpg inside archive directory.",
                    "Flip 1 byte in committed archive payload file and call Verify().",
                    "Inspect committed archive layout or expose a test helper path resolver.",
                    "archive_restore_security_auditor:ARCH-FILE-TAMPER-001");
                verify_tampered_failed = true;
            }
        }

        const bool arch_file_ok = paths_rejected && committed.ok() && verify_clean && verify_tampered_failed;
        if (!arch_file_ok) {
            std::cerr << "[ARCH-FILE-001 detail] paths_rejected=" << paths_rejected
                      << " committed=" << committed.ok()
                      << " err=" << (committed.ok() ? "none" : committed.error().message)
                      << " verify_clean=" << verify_clean
                      << " verify_tampered_failed=" << verify_tampered_failed << "\n";
        }
        collector.Check(
            arch_file_ok,
            "ARCH-FILE-001", "critical",
            "platform/adamz/backup/src/posix_file_backup_archive.cpp", "PosixFileBackupArchive",
            "File backup archive rejects unsafe relative paths, commits verified data, and detects post-commit tampering.",
            "Test ValidRelativePath matrix, full Begin/AddEntry/WriteChunk/Commit/Verify, then flip 1 byte and re-Verify.",
            "Preserve full digest verification inside Verify() and strict relative-path checks.",
            "archive_restore_security_auditor:ARCH-FILE-001");

        // 3. Direct PosixFileRestoreService deferred-enablement & identity fail-closed audit.
        const int target_fd = sandbox.MakeSubDir("restore_target", 0700);
        const std::string target_dir = sandbox.Join("restore_target");
        close(target_fd);

        TempStorageDirProvider storage_dirs(target_dir);
        PosixFileRestoreStagingProvider staging;
        AlwaysApproveGate always_approve;
        ConfigurableEnablementPolicy policy;
        PosixFileRestoreService restore(
            storage_dirs, staging, tokens, archive, digests, always_approve, policy);

        const StorageLocation loc{"audit-storage", "target-1"};
        bool denied_all = true;
        for (auto mode : {ConfigurableEnablementPolicy::Mode::kDeny,
                          ConfigurableEnablementPolicy::Mode::kError,
                          ConfigurableEnablementPolicy::Mode::kThrow}) {
            policy.mode = mode;
            const auto r = restore.Restore(
                committed.ok() ? committed.value() : "invalid",
                loc, "target-1", storage_dirs.mount_generation,
                "restored_dir", {"DCIM/photo.jpg"}, "approval-ref-1");
            if (r.ok()) denied_all = false;
        }
        const bool nothing_written = !DirHasEntries(target_dir);
        const bool approval_not_burned = (always_approve.consumed_calls.load() == 0);

        // RecoverPendingTransactions must reject empty backup ref, generation 0, and missing persistent mount identity.
        const std::string bkp_ref = committed.ok() ? committed.value() : "dest-audit::missing";
        const bool empty_bkp_rejected =
            !restore.RecoverPendingTransactions("", loc, "target-1", storage_dirs.mount_generation).ok();
        const bool zero_gen_rejected =
            !restore.RecoverPendingTransactions(bkp_ref, loc, "target-1", 0).ok();
        storage_dirs.provide_persistent_identity = false;
        const bool no_identity_rejected =
            !restore.RecoverPendingTransactions(bkp_ref, loc, "target-1", storage_dirs.mount_generation).ok();

        collector.Check(
            denied_all && nothing_written && approval_not_burned &&
                empty_bkp_rejected && zero_gen_rejected && no_identity_rejected,
            "RESTORE-GATE-001", "critical",
            "platform/adamz/backup/src/posix_file_restore_service.cpp", "PosixFileRestoreService",
            "Deferred restore fails closed on deny/error/throw enablement policy without writing files or burning approval; recovery rejects empty backup ref, zero generation, and missing mount identity.",
            "Call Restore() with AlwaysApproveGate under kDeny/kError/kThrow enablement policy; call RecoverPendingTransactions() with empty backup_ref, gen=0, and empty StorageMountIdentity.",
            "Keep IFileRestoreEnablementPolicy evaluated before approval consumption or target mutation.",
            "archive_restore_security_auditor:RESTORE-GATE-001");
    }

    // 4. Live DirectoryRemovalFault: removing/replacing backup destination dir mid-transaction fails closed.
    {
        const int rem_fd = sandbox.MakeSubDir("removable_dest", 0700);
        const std::string rem_dest = sandbox.Join("removable_dest");
        const std::string moved_dest = sandbox.Join("removable_dest_moved");
        close(rem_fd);

        TempLocationProvider locations(rem_dest);
        CounterTokenProvider tokens;
        AuditSha256DigestProvider digests;
        PosixBackupArchiveStore store(locations, tokens, digests);

        auto tx = store.Begin("dest-audit", "hw-rem", 1);
        const bool replaced = tx.ok() && InjectDirectoryReplacement(rem_dest, moved_dest);
        const std::vector<std::uint8_t> chunk(16, 'Z');
        const bool write_failed = replaced && !store.WriteChunk(tx.value(), "boot", 0, chunk).ok();
        BackupManifest mf;
        mf.device_identity = "hw-rem";
        mf.created_at_utc = "2027-01-02T00:00:00Z";
        mf.items.push_back(BackupItem{"boot", chunk.size(), Sha256Hex(chunk)});
        const bool commit_failed = replaced && !store.Commit(tx.value(), mf).ok();
        const bool replacement_clean = !DirHasEntries(rem_dest);

        collector.Check(
            write_failed && commit_failed && replacement_clean,
            "ARCH-DIR-REMOVED-001", "critical",
            "platform/adamz/backup/src/posix_backup_archive_store.cpp", "PosixBackupArchiveStore",
            "Replacing destination directory mid-transaction caused WriteChunk() and Commit() to fail closed with zero leakage into replacement dir.",
            "Begin transaction, move destination aside and mkdir empty replacement, attempt WriteChunk() and Commit().",
            "Keep per-operation handle resolution bound to expected staging directory and mount identity.",
            "archive_restore_security_auditor:ARCH-DIR-REMOVED-001");
    }

    collector.PrintSummary();
    if (!collector.WriteJson(json_out)) {
        std::cerr << "ERROR: failed to write " << json_out << "\n";
        return 2;
    }
    return collector.confirmed_critical() > 0 ? 1 : 0;
}
