#include "adamz/backup/posix_file_restore_service.h"
#include "adamz/backup/authorization_file_restore_approval_gate.h"

#include <dirent.h>
#include <fcntl.h>
#include <iostream>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cstdio>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace adamz;

core::Error Error(core::ErrorCode code, const std::string& message) {
    return {code, message, "restore-test", false, false};
}

std::string Digest(const std::string& bytes) {
    std::uint64_t value = 1469598103934665603ULL;
    for (const unsigned char byte : bytes) {
        value ^= byte;
        value *= 1099511628211ULL;
    }
    std::string result(64, '0');
    for (int i = 0; i < 16; ++i)
        result[63 - i] = "0123456789abcdef"[(value >> (i * 4)) & 15];
    return result;
}

class DigestSession final : public backup::IBackupDigestSession {
public:
    std::uint64_t value{1469598103934665603ULL};
    core::Result<bool> Update(const std::vector<std::uint8_t>& bytes) override {
        for (const auto byte : bytes) {
            value ^= byte;
            value *= 1099511628211ULL;
        }
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> Finish() override {
        std::string result(64, '0');
        for (int i = 0; i < 16; ++i)
            result[63 - i] = "0123456789abcdef"[(value >> (i * 4)) & 15];
        return core::Result<std::string>::Success(result);
    }
};

class Digests final : public backup::IBackupDigestProvider {
public:
    unsigned int calls{0};
    unsigned int throw_on_call{0};
    core::Result<std::unique_ptr<backup::IBackupDigestSession>> CreateSha256() override {
        ++calls;
        if (throw_on_call != 0 && calls == throw_on_call) {
            throw std::runtime_error("injected digest provider failure");
        }
        std::unique_ptr<backup::IBackupDigestSession> value(new DigestSession());
        return core::Result<std::unique_ptr<backup::IBackupDigestSession>>::Success(std::move(value));
    }
};

class DirectoryProvider final : public storage::IStorageDirectoryProvider {
public:
    explicit DirectoryProvider(std::string path) : path_(std::move(path)) {}
    void SetFilesystemIdentity(std::string identity) {
        filesystem_identity_ = std::move(identity);
    }
    void SetStableAcrossRestart(bool stable) {
        stable_across_restart_ = stable;
    }
    core::Result<storage::StorageDirectoryHandle> OpenLocationDirectory(
        const storage::StorageLocation& location) override {
        if (location.provider_id != "test-provider" || location.opaque_location_id != "target")
            return core::Result<storage::StorageDirectoryHandle>::Failure(
                Error(core::ErrorCode::kTargetNotFound, "unknown target"));
        const int fd = open(path_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0) return core::Result<storage::StorageDirectoryHandle>::Failure(
            Error(core::ErrorCode::kIoFailure, "open target failed"));
        struct stat root{};
        if (fstat(fd, &root) != 0) {
            close(fd);
            return core::Result<storage::StorageDirectoryHandle>::Failure(
                Error(core::ErrorCode::kIoFailure, "stat target failed"));
        }
        storage::StorageMountIdentity identity;
        identity.filesystem_identity = filesystem_identity_;
        identity.root_device_id = static_cast<std::uint64_t>(root.st_dev);
        identity.root_inode_id = static_cast<std::uint64_t>(root.st_ino);
        identity.stable_across_restart = stable_across_restart_;
        return core::Result<storage::StorageDirectoryHandle>::Success(
            {fd, 7, std::make_shared<int>(7), identity});
    }
private:
    std::string path_;
    std::string filesystem_identity_{"test-filesystem-identity"};
    bool stable_across_restart_{true};
};

class Tokens final : public storage::IStorageOpaqueTokenProvider {
public:
    core::Result<std::string> GenerateToken() override {
        return core::Result<std::string>::Success("restore-token-" + std::to_string(++next_));
    }
private:
    unsigned int next_{0};
};

class Archive final : public backup::IFileBackupArchiveReader {
public:
    backup::FileBackupManifest manifest;
    std::string payload{"hello"};
    bool verified{true};
    bool fail_read{false};
    bool corrupt_read{false};
    std::function<void()> on_read;
    int verify_calls{0};
    std::string accepted_reference{"backup-ref"};

    core::Result<backup::FileBackupManifest> LoadManifest(const std::string& ref) override {
        if (ref != accepted_reference) return core::Result<backup::FileBackupManifest>::Failure(
            Error(core::ErrorCode::kTargetNotFound, "unknown backup"));
        return core::Result<backup::FileBackupManifest>::Success(manifest);
    }
    core::Result<std::vector<std::uint8_t>> ReadChunk(
        const std::string& ref, const std::string& path,
        std::uint64_t offset, std::uint32_t length) override {
        if (ref != accepted_reference || path != "docs/hello.txt" ||
            offset > payload.size() || length > payload.size() - offset || fail_read) {
            return core::Result<std::vector<std::uint8_t>>::Failure(
                Error(core::ErrorCode::kIoFailure, "injected archive read failure"));
        }
        if (on_read) on_read();
        std::string bytes = payload.substr(static_cast<std::size_t>(offset), length);
        if (corrupt_read && !bytes.empty()) bytes[0] ^= 1;
        return core::Result<std::vector<std::uint8_t>>::Success(
            std::vector<std::uint8_t>(bytes.begin(), bytes.end()));
    }
    core::Result<bool> Verify(const std::string& ref) override {
        ++verify_calls;
        if (ref != accepted_reference) return core::Result<bool>::Failure(
            Error(core::ErrorCode::kTargetNotFound, "unknown backup"));
        return core::Result<bool>::Success(verified);
    }
    core::Result<std::string> DestinationReferenceForBackup(
        const std::string& ref) override {
        if (ref != accepted_reference) return core::Result<std::string>::Failure(
            Error(core::ErrorCode::kTargetNotFound, "unknown backup"));
        return core::Result<std::string>::Success("destination");
    }
};

class PresenceVerifier final : public security::ITrustedUserPresenceVerifier {
public:
    core::Result<bool> VerifyAndConsume(
        const security::ApprovalScope&, const std::string& evidence,
        std::uint64_t now) override {
        ++calls;
        return core::Result<bool>::Success(allow && evidence == "presence-evidence" && now == 100);
    }
    bool allow{true};
    int calls{0};
};
class MonotonicClock final : public security::ITrustedMonotonicClock {
public:
    std::uint64_t NowSeconds() const override { return 100; }
};
class Enablement final : public backup::IFileRestoreEnablementPolicy {
public:
    std::string accepted_backup{"backup-ref"};
    std::string accepted_target{"target-ref"};
    core::Result<bool> IsRestoreEnabled(
        const std::string& backup_reference, const std::string& manifest_fingerprint,
        const std::string& backup_destination,
        const storage::StorageLocation& location, const std::string& target,
        std::uint64_t generation) const override {
        return core::Result<bool>::Success(
            allow && backup_reference == accepted_backup && !manifest_fingerprint.empty() &&
            backup_destination == "destination" &&
            location.provider_id == "test-provider" &&
            location.opaque_location_id == "target" && target == accepted_target &&
            generation == 7);
    }
    bool allow{true};
};
class Approval final : public backup::IFileRestoreApprovalGate {
public:
    std::string accepted_backup{"backup-ref"};
    std::string accepted_target{"target-ref"};
    std::string accepted_name{"Restored"};
    bool allow{true};
    int calls{0};
    std::string seen_fingerprint;
    core::Result<bool> ConsumeRestoreApproval(
        const std::string& authorization, const std::string& backup,
        const std::string& fingerprint, const std::string& target,
        std::uint64_t generation, const std::string& name,
        const std::vector<std::string>& selection) override {
        ++calls;
        seen_fingerprint = fingerprint;
        return core::Result<bool>::Success(
            allow && authorization == "one-time-approval" && backup == accepted_backup &&
            !fingerprint.empty() && target == accepted_target && generation == 7 &&
            name == accepted_name && selection == std::vector<std::string>{"docs"});
    }
};

bool Exists(const std::string& path) {
    struct stat st {};
    return lstat(path.c_str(), &st) == 0;
}

#pragma pack(push, 1)
struct TestRestoreJournalRecord {
    char magic[8];
    std::uint32_t version;
    std::uint64_t target_device;
    std::uint64_t target_inode;
    char filesystem_identity[257];
    std::uint64_t stage_device;
    std::uint64_t stage_inode;
    char stage_name[96];
    char final_name[256];
    std::uint32_t checksum;
};
#pragma pack(pop)
std::uint32_t TestJournalChecksum(const TestRestoreJournalRecord& record) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(&record);
    std::uint32_t value = 2166136261U;
    for (std::size_t i = 0; i < offsetof(TestRestoreJournalRecord, checksum); ++i) {
        value ^= bytes[i];
        value *= 16777619U;
    }
    return value;
}

bool HasJournal(const std::string& root) {
    const int fd = open(root.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    DIR* directory = fdopendir(fd);
    assert(directory != nullptr);
    bool found = false;
    while (auto* item = readdir(directory)) {
        if (std::string(item->d_name).rfind(".adamz-restore-journal-", 0) == 0)
            found = true;
    }
    closedir(directory);
    return found;
}

bool HasStaging(const std::string& root) {
    const int fd = open(root.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    DIR* directory = fdopendir(fd);
    assert(directory != nullptr);
    bool found = false;
    while (auto* item = readdir(directory)) {
        if (std::string(item->d_name).rfind(".adamz-restore-tmp-", 0) == 0)
            found = true;
    }
    closedir(directory);
    return found;
}

std::string ReadFile(const std::string& path) {
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    assert(fd >= 0);
    char bytes[32]{};
    const auto n = read(fd, bytes, sizeof(bytes));
    close(fd);
    assert(n >= 0);
    return std::string(bytes, static_cast<std::size_t>(n));
}

void RemoveTree(const std::string& path) {
    const std::string file = path + "/Restored/docs/hello.txt";
    (void)unlink(file.c_str());
    (void)rmdir((path + "/Restored/docs").c_str());
    (void)rmdir((path + "/Restored").c_str());
    (void)unlink((path + "/Restored").c_str());
    (void)rmdir(path.c_str());
}
}  // namespace

class OneShotFaultInjector final : public backup::IFileRestoreFaultInjector {
public:
    explicit OneShotFaultInjector(backup::FileRestoreCheckpoint checkpoint)
        : checkpoint_(checkpoint) {}
    bool InterruptAfter(backup::FileRestoreCheckpoint checkpoint) noexcept override {
        if (!triggered_ && checkpoint == checkpoint_) {
            triggered_ = true;
            return true;
        }
        return false;
    }
    bool triggered() const noexcept { return triggered_; }
private:
    backup::FileRestoreCheckpoint checkpoint_;
    bool triggered_{false};
};

int main() {
    char target_template[] = "/tmp/adamz-file-restore-test-XXXXXX";
    char* target = mkdtemp(target_template);
    assert(target != nullptr);
    const std::string root(target);

    DirectoryProvider directories(root);
    backup::PosixFileRestoreStagingProvider staging;
    Tokens tokens;
    Digests digests;
    Archive archive;
    archive.manifest.format_version = 1;
    archive.manifest.total_bytes = 5;
    backup::FileBackupRecord directory;
    directory.relative_path = "docs";
    directory.type = backup::FileBackupEntryType::kDirectory;
    directory.mode = 0700;
    backup::FileBackupRecord file;
    file.relative_path = "docs/hello.txt";
    file.type = backup::FileBackupEntryType::kRegularFile;
    file.size_bytes = 5;
    file.mode = 0644;
    file.content_digest = Digest("hello");
    archive.manifest.entries = {directory, file};

    Approval approvals;
    Enablement enablement;
    backup::PosixFileRestoreService service(
        directories, staging, tokens, archive, digests, approvals, enablement);
    const storage::StorageLocation location{"test-provider", "target"};

    // A symlink planted at the reserved private namespace must never be followed.
    assert(symlink("/tmp", (root + "/.adamz-restore-private").c_str()) == 0);
    auto unsafe_namespace = service.Restore("backup-ref", location, "target-ref", 7,
        "UnsafeNamespace", {"docs"}, "one-time-approval");
    assert(!unsafe_namespace.ok() &&
           unsafe_namespace.error().code == core::ErrorCode::kUnsupportedCapability &&
           approvals.calls == 0 && !Exists(root + "/UnsafeNamespace"));
    assert(unlink((root + "/.adamz-restore-private").c_str()) == 0);

    // A shared writable target lets another UID replace staging entries.
    // Reject it before consuming approval or creating any restore state.
    assert(chmod(root.c_str(), 0777) == 0);
    auto shared_writable = service.Restore("backup-ref", location, "target-ref", 7,
        "SharedWritable", {"docs"}, "one-time-approval");
    assert(!shared_writable.ok() &&
           shared_writable.error().code == core::ErrorCode::kPreconditionFailed &&
           approvals.calls == 0 && !Exists(root + "/.adamz-restore-private"));
    assert(chmod(root.c_str(), 0700) == 0);

    // Locking the directory inode prevents an attacker from replacing a
    // named lock file on writable external media to bypass serialization.
    const int competing_lock = open(root.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    assert(competing_lock >= 0 && flock(competing_lock, LOCK_EX | LOCK_NB) == 0);
    auto locked = service.Restore("backup-ref", location, "target-ref", 7,
                                  "Locked", {"docs"}, "one-time-approval");
    assert(!locked.ok() && !Exists(root + "/Locked") && !Exists(root + "/.adamz-restore-private"));
    assert(approvals.calls == 0);  // Lock contention must not consume approval.
    assert(flock(competing_lock, LOCK_UN) == 0);
    close(competing_lock);

    // Production provider references can exceed 512 bytes. Exercise the
    // full 1024-byte destination/backup reference contract end to end.
    const std::string long_backup_reference(700, 'b');
    const std::string long_target_reference(700, 't');
    archive.accepted_reference = long_backup_reference;
    enablement.accepted_backup = long_backup_reference;
    enablement.accepted_target = long_target_reference;
    approvals.accepted_backup = long_backup_reference;
    approvals.accepted_target = long_target_reference;
    auto restored = service.Restore(long_backup_reference, location, long_target_reference, 7,
                                    "Restored", {"docs"}, "one-time-approval");
    assert(restored.ok() && restored.value() == "Restored");
    assert(ReadFile(root + "/Restored/docs/hello.txt") == "hello");
    assert(approvals.calls == 1 && !approvals.seen_fingerprint.empty());
    assert(!HasStaging(root + "/.adamz-restore-private"));
    assert(!HasJournal(root + "/.adamz-restore-private"));

    // Simulate process loss immediately after atomic publication. A newly
    // constructed service must reconcile the durable journal and preserve the
    // already-published payload rather than deleting or duplicating it.
    approvals.accepted_name = "CrashAfterPublish";
    OneShotFaultInjector crash_after_publish(backup::FileRestoreCheckpoint::kPublished);
    backup::PosixFileRestoreService interrupted_service(
        directories, staging, tokens, archive, digests, approvals, enablement, {}, &crash_after_publish);
    auto interrupted_publish = interrupted_service.Restore(
        long_backup_reference, location, long_target_reference, 7,
        "CrashAfterPublish", {"docs"}, "one-time-approval");
    assert(!interrupted_publish.ok() && crash_after_publish.triggered() &&
           interrupted_publish.error().code == core::ErrorCode::kRecoveryRequired &&
           Exists(root + "/CrashAfterPublish"));
    backup::PosixFileRestoreService restarted_service(
        directories, staging, tokens, archive, digests, approvals, enablement);
    auto reconciled_publish = restarted_service.RecoverPendingTransactions(
        long_backup_reference, location, long_target_reference, 7);
    assert(reconciled_publish.ok() && reconciled_publish.value() &&
           ReadFile(root + "/CrashAfterPublish/docs/hello.txt") == "hello" &&
           !HasJournal(root + "/.adamz-restore-private") &&
           !HasStaging(root + "/.adamz-restore-private"));
    assert(unlink((root + "/CrashAfterPublish/docs/hello.txt").c_str()) == 0);
    assert(rmdir((root + "/CrashAfterPublish/docs").c_str()) == 0);
    assert(rmdir((root + "/CrashAfterPublish").c_str()) == 0);
    // Simulate process loss across every remaining durable checkpoint. Pre-
    // publish crashes must roll back staging and retire the journal with no
    // target created; post-publish crashes must preserve and finalize the
    // already-published payload and retire the journal.
    struct CheckpointCase {
        backup::FileRestoreCheckpoint checkpoint;
        const char* dir_name;
        bool expect_published;
    };
    const CheckpointCase checkpoint_cases[] = {
        {backup::FileRestoreCheckpoint::kJournalCreated, "CrashJournalCreated", false},
        {backup::FileRestoreCheckpoint::kStageIdentityJournaled, "CrashStageIdentity", false},
        {backup::FileRestoreCheckpoint::kStageDurable, "CrashStageDurable", false},
        {backup::FileRestoreCheckpoint::kPublicationDurable, "CrashPubDurable", true},
        {backup::FileRestoreCheckpoint::kFinalized, "CrashFinalized", true},
    };
    struct stat checkpoint_root_status {};
    assert(stat(root.c_str(), &checkpoint_root_status) == 0);
    for (const auto& tc : checkpoint_cases) {
        approvals.accepted_name = tc.dir_name;
        OneShotFaultInjector injector(tc.checkpoint);
        backup::PosixFileRestoreService crashed(
            directories, staging, tokens, archive, digests, approvals, enablement, {}, &injector);
        auto interrupted = crashed.Restore(
            long_backup_reference, location, long_target_reference, 7,
            tc.dir_name, {"docs"}, "one-time-approval");
        const std::string target_dir = root + "/" + tc.dir_name;
        assert(!interrupted.ok() && injector.triggered() &&
               interrupted.error().code == core::ErrorCode::kRecoveryRequired &&
               HasJournal(root + "/.adamz-restore-private") &&
               Exists(target_dir) == tc.expect_published);
        backup::PosixFileRestoreService restarted(
            directories, staging, tokens, archive, digests, approvals, enablement);
        auto recovered = restarted.RecoverPendingTransactions(
            long_backup_reference, location, long_target_reference, 7);
        assert(recovered.ok() && recovered.value() &&
               !HasJournal(root + "/.adamz-restore-private") &&
               !HasStaging(root + "/.adamz-restore-private") &&
               Exists(target_dir) == tc.expect_published);
        if (tc.expect_published) {
            const std::string file_path = target_dir + "/docs/hello.txt";
            struct stat dir_st {}, file_st {};
            assert(ReadFile(file_path) == "hello");
            assert(stat(target_dir.c_str(), &dir_st) == 0 &&
                   stat(file_path.c_str(), &file_st) == 0 &&
                   dir_st.st_uid == checkpoint_root_status.st_uid &&
                   dir_st.st_gid == checkpoint_root_status.st_gid &&
                   (dir_st.st_mode & 0777) == 0700 &&
                   file_st.st_uid == checkpoint_root_status.st_uid &&
                   file_st.st_gid == checkpoint_root_status.st_gid &&
                   (file_st.st_mode & 0777) == 0644);
            assert(unlink(file_path.c_str()) == 0);
            assert(rmdir((target_dir + "/docs").c_str()) == 0);
            assert(rmdir(target_dir.c_str()) == 0);
        } else if (tc.checkpoint == backup::FileRestoreCheckpoint::kStageDurable) {
            // After a pre-publish crash is reconciled, a fresh restore to the
            // same target name must succeed cleanly.
            auto retried = restarted.Restore(
                long_backup_reference, location, long_target_reference, 7,
                tc.dir_name, {"docs"}, "one-time-approval");
            assert(retried.ok() && retried.value() == tc.dir_name &&
                   ReadFile(target_dir + "/docs/hello.txt") == "hello" &&
                   !HasJournal(root + "/.adamz-restore-private") &&
                   !HasStaging(root + "/.adamz-restore-private"));
            assert(unlink((target_dir + "/docs/hello.txt").c_str()) == 0);
            assert(rmdir((target_dir + "/docs").c_str()) == 0);
            assert(rmdir(target_dir.c_str()) == 0);
        }
    }
    approvals.accepted_name = "Restored";

    // Interrupt only after journal unlink and private-namespace fsync. The
    // published payload is already committed; a fresh service must preserve it
    // even though there is no pending journal left to replay.
    approvals.accepted_name = "CrashAfterJournalRetirement";
    OneShotFaultInjector crash_after_retirement(backup::FileRestoreCheckpoint::kJournalRetired);
    backup::PosixFileRestoreService retirement_interrupted_service(
        directories, staging, tokens, archive, digests, approvals, enablement, {}, &crash_after_retirement);
    auto interrupted_retirement = retirement_interrupted_service.Restore(
        long_backup_reference, location, long_target_reference, 7,
        "CrashAfterJournalRetirement", {"docs"}, "one-time-approval");
    assert(!interrupted_retirement.ok() && crash_after_retirement.triggered() &&
           interrupted_retirement.error().code == core::ErrorCode::kRecoveryRequired &&
           Exists(root + "/CrashAfterJournalRetirement") &&
           ReadFile(root + "/CrashAfterJournalRetirement/docs/hello.txt") == "hello" &&
           !HasJournal(root + "/.adamz-restore-private"));
    backup::PosixFileRestoreService retirement_restarted_service(
        directories, staging, tokens, archive, digests, approvals, enablement);
    auto retirement_recovery = retirement_restarted_service.RecoverPendingTransactions(
        long_backup_reference, location, long_target_reference, 7);
    assert(retirement_recovery.ok() && retirement_recovery.value() &&
           ReadFile(root + "/CrashAfterJournalRetirement/docs/hello.txt") == "hello" &&
           !HasJournal(root + "/.adamz-restore-private"));
    assert(unlink((root + "/CrashAfterJournalRetirement/docs/hello.txt").c_str()) == 0);
    assert(rmdir((root + "/CrashAfterJournalRetirement/docs").c_str()) == 0);
    assert(rmdir((root + "/CrashAfterJournalRetirement").c_str()) == 0);
    approvals.accepted_name = "Restored";

    // The target root must never contain restore staging names anymore.
    assert(!HasStaging(root));
    struct stat target_status {}, restored_status {}, restored_file_status {};
    assert(stat(root.c_str(), &target_status) == 0);
    assert(stat((root + "/Restored").c_str(), &restored_status) == 0);
    assert(stat((root + "/Restored/docs/hello.txt").c_str(), &restored_file_status) == 0);
    assert(restored_status.st_uid == target_status.st_uid &&
           restored_status.st_gid == target_status.st_gid &&
           (restored_status.st_mode & 0777) == 0700);
    assert(restored_file_status.st_uid == target_status.st_uid &&
           restored_file_status.st_gid == target_status.st_gid &&
           (restored_file_status.st_mode & 0777) == 0644);

    // Subsequent negative cases use the ordinary fixture references.
    archive.accepted_reference = "backup-ref";
    enablement.accepted_backup = "backup-ref";
    enablement.accepted_target = "target-ref";
    approvals.accepted_backup = "backup-ref";
    approvals.accepted_target = "target-ref";

    // Replace the staging name after the service opens it. The service must
    // refuse publication when the name no longer identifies its open inode.
    bool substituted_stage = false;
    approvals.accepted_name = "StageSubstitution";
    archive.on_read = [&] {
        if (substituted_stage) return;
        DIR* scan = opendir((root + "/.adamz-restore-private").c_str());
        assert(scan != nullptr);
        std::string stage_name;
        while (auto* item = readdir(scan)) {
            const std::string name(item->d_name);
            if (name.rfind(".adamz-restore-tmp-", 0) == 0) {
                stage_name = name;
                break;
            }
        }
        closedir(scan);
        assert(!stage_name.empty());
        assert(std::rename(((root + "/.adamz-restore-private") + "/" + stage_name).c_str(),
                      ((root + "/.adamz-restore-private") + "/.captured-restore-stage").c_str()) == 0);
        assert(mkdir(((root + "/.adamz-restore-private") + "/" + stage_name).c_str(), 0700) == 0);
        substituted_stage = true;
    };
    auto substituted = service.Restore("backup-ref", location, "target-ref", 7,
        "StageSubstitution", {"docs"}, "one-time-approval");
    archive.on_read = {};
    if (!substituted_stage || substituted.ok() ||
        substituted.error().code != core::ErrorCode::kRecoveryRequired ||
        Exists(root + "/StageSubstitution")) {
        std::cerr << "DEBUG stage substitution: hook=" << substituted_stage
                  << " ok=" << substituted.ok()
                  << " error=" << (substituted.ok() ? -1 : static_cast<int>(substituted.error().code))
                  << " published=" << Exists(root + "/StageSubstitution")
                  << " staging=" << HasStaging(root + "/.adamz-restore-private") << '\\n';
    }
    assert(substituted_stage && !substituted.ok() &&
           substituted.error().code == core::ErrorCode::kRecoveryRequired &&
           !Exists(root + "/StageSubstitution"));
    assert(HasStaging(root + "/.adamz-restore-private") && Exists((root + "/.adamz-restore-private") + "/.captured-restore-stage/docs/hello.txt"));
    assert(unlink(((root + "/.adamz-restore-private") + "/.captured-restore-stage/docs/hello.txt").c_str()) == 0);
    assert(rmdir(((root + "/.adamz-restore-private") + "/.captured-restore-stage/docs").c_str()) == 0);
    assert(rmdir(((root + "/.adamz-restore-private") + "/.captured-restore-stage").c_str()) == 0);
    // The journal intentionally remains because the staging inode was
    // substituted. The test performs explicit reconciliation of that record.
    DIR* substituted_journal_scan = opendir((root + "/.adamz-restore-private").c_str());
    assert(substituted_journal_scan != nullptr);
    std::string substituted_journal_name;
    while (auto* item = readdir(substituted_journal_scan)) {
        const std::string name(item->d_name);
        if (name.rfind(".adamz-restore-journal-", 0) == 0) {
            assert(substituted_journal_name.empty());
            substituted_journal_name = name;
        }
    }
    closedir(substituted_journal_scan);
    assert(!substituted_journal_name.empty());
    assert(unlink(((root + "/.adamz-restore-private") + "/" +
                   substituted_journal_name).c_str()) == 0);
    DIR* substituted_scan = opendir((root + "/.adamz-restore-private").c_str());
    assert(substituted_scan != nullptr);
    std::string substituted_name;
    while (auto* item = readdir(substituted_scan)) {
        const std::string name(item->d_name);
        if (name.rfind(".adamz-restore-tmp-", 0) == 0) substituted_name = name;
    }
    closedir(substituted_scan);
    assert(!substituted_name.empty());
    assert(rmdir(((root + "/.adamz-restore-private") + "/" + substituted_name).c_str()) == 0);

    // A provider exception leaves a durable journal. Recovery on the next
    // recovery startup safely removes the incomplete staged tree.
    approvals.accepted_name = "ExceptionInterrupted";
    digests.throw_on_call = digests.calls + 2;
    auto provider_exception = service.Restore(
        "backup-ref", location, "target-ref", 7,
        "ExceptionInterrupted", {"docs"}, "one-time-approval");
    assert(!provider_exception.ok() &&
           provider_exception.error().code == core::ErrorCode::kRecoveryRequired &&
           HasStaging(root + "/.adamz-restore-private"));
    DIR* journal_scan = opendir((root + "/.adamz-restore-private").c_str());
    assert(journal_scan != nullptr);
    std::string journal_name;
    while (auto* item = readdir(journal_scan)) {
        const std::string name(item->d_name);
        if (name.rfind(".adamz-restore-journal-", 0) == 0) journal_name = name;
    }
    closedir(journal_scan);
    assert(!journal_name.empty());
    const std::string journal_path = (root + "/.adamz-restore-private") + "/" + journal_name;
    int journal_fd = open(journal_path.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    assert(journal_fd >= 0);
    unsigned char original_byte = 0;
    assert(pread(journal_fd, &original_byte, 1, 40) == 1);
    const unsigned char damaged_byte = static_cast<unsigned char>(original_byte ^ 0x5a);
    assert(pwrite(journal_fd, &damaged_byte, 1, 40) == 1 && fsync(journal_fd) == 0);
    close(journal_fd);
    enablement.allow = false;
    auto disabled_recovery = service.RecoverPendingTransactions(
        "backup-ref", location, "target-ref", 7);
    assert(!disabled_recovery.ok() &&
           disabled_recovery.error().code == core::ErrorCode::kUnsupportedCapability &&
           HasStaging(root + "/.adamz-restore-private") &&
           HasJournal(root + "/.adamz-restore-private"));
    enablement.allow = true;

    directories.SetStableAcrossRestart(false);
    auto unstable_mount = service.RecoverPendingTransactions(
        "backup-ref", location, "target-ref", 7);
    assert(!unstable_mount.ok() &&
           unstable_mount.error().code == core::ErrorCode::kPreconditionFailed &&
           HasStaging(root + "/.adamz-restore-private") &&
           HasJournal(root + "/.adamz-restore-private"));
    directories.SetStableAcrossRestart(true);

    // A changed persistent filesystem identity must not reconcile a journal
    // even when the current root device/inode tuple happens to match.
    directories.SetFilesystemIdentity("different-filesystem-identity");
    auto wrong_filesystem_identity = service.RecoverPendingTransactions(
        "backup-ref", location, "target-ref", 7);
    assert(!wrong_filesystem_identity.ok() &&
           wrong_filesystem_identity.error().code == core::ErrorCode::kRecoveryRequired &&
           HasStaging(root + "/.adamz-restore-private") &&
           HasJournal(root + "/.adamz-restore-private"));
    directories.SetFilesystemIdentity("test-filesystem-identity");
    auto corrupt_journal = service.RecoverPendingTransactions("backup-ref", location, "target-ref", 7);
    assert(!corrupt_journal.ok() &&
           corrupt_journal.error().code == core::ErrorCode::kRecoveryRequired &&
           HasStaging(root + "/.adamz-restore-private") &&
           HasJournal(root + "/.adamz-restore-private"));
    journal_fd = open(journal_path.c_str(), O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
    assert(journal_fd >= 0);
    assert(pwrite(journal_fd, &original_byte, 1, 40) == 1 && fsync(journal_fd) == 0);
    assert(lseek(journal_fd, 0, SEEK_END) == static_cast<off_t>(2 * sizeof(TestRestoreJournalRecord)));
    const unsigned char trailing = 0xa5;
    assert(write(journal_fd, &trailing, 1) == 1 && fsync(journal_fd) == 0);
    close(journal_fd);
    auto trailing_journal = service.RecoverPendingTransactions(
        "backup-ref", location, "target-ref", 7);
    assert(!trailing_journal.ok() &&
           trailing_journal.error().code == core::ErrorCode::kRecoveryRequired &&
           HasStaging(root + "/.adamz-restore-private") &&
           HasJournal(root + "/.adamz-restore-private"));
    journal_fd = open(journal_path.c_str(), O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
    assert(journal_fd >= 0 && ftruncate(journal_fd, 2 * sizeof(TestRestoreJournalRecord)) == 0 &&
           fsync(journal_fd) == 0);
    close(journal_fd);
    auto exception_recovery = service.RecoverPendingTransactions("backup-ref", location, "target-ref", 7);
    assert(exception_recovery.ok() && exception_recovery.value() &&
           !HasStaging(root + "/.adamz-restore-private") &&
           !HasJournal(root + "/.adamz-restore-private") &&
           !Exists(root + "/ExceptionInterrupted"));
    digests.throw_on_call = 0;
    approvals.accepted_name = "AfterRecovery";
    auto after_recovery = service.Restore(
        "backup-ref", location, "target-ref", 7,
        "AfterRecovery", {"docs"}, "one-time-approval");
    assert(after_recovery.ok() &&
           ReadFile(root + "/AfterRecovery/docs/hello.txt") == "hello" &&
           !HasJournal(root + "/.adamz-restore-private"));

    // Simulate a crash after the atomic rename but before journal retirement.
    // Startup recovery must recognize the exact published inode, finalize its
    // private top-level permissions, and retire only the matching journal.
    struct stat root_identity{}, published_identity{};
    assert(stat(root.c_str(), &root_identity) == 0);
    assert(mkdir((root + "/CrashPublished").c_str(), 0755) == 0);
    assert(stat((root + "/CrashPublished").c_str(), &published_identity) == 0);
    TestRestoreJournalRecord published_journal{};
    std::memcpy(published_journal.magic, "ADMRSTJ1", 8);
    published_journal.version = 2;
    published_journal.target_device = static_cast<std::uint64_t>(root_identity.st_dev);
    published_journal.target_inode = static_cast<std::uint64_t>(root_identity.st_ino);
    std::strcpy(published_journal.filesystem_identity, "test-filesystem-identity");
    published_journal.stage_device = static_cast<std::uint64_t>(published_identity.st_dev);
    published_journal.stage_inode = static_cast<std::uint64_t>(published_identity.st_ino);
    std::strcpy(published_journal.stage_name, ".adamz-restore-tmp-crash-token");
    std::strcpy(published_journal.final_name, "CrashPublished");
    published_journal.checksum = TestJournalChecksum(published_journal);
    const std::string published_journal_path =
        (root + "/.adamz-restore-private") + "/.adamz-restore-journal-crash-token";
    const int published_journal_fd = open(published_journal_path.c_str(),
        O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    assert(published_journal_fd >= 0);
    assert(write(published_journal_fd, &published_journal, sizeof(published_journal)) ==
           static_cast<ssize_t>(sizeof(published_journal)));
    assert(fsync(published_journal_fd) == 0);
    close(published_journal_fd);
    const int private_namespace_fd = open((root + "/.adamz-restore-private").c_str(),
        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    assert(private_namespace_fd >= 0 && fsync(private_namespace_fd) == 0);
    close(private_namespace_fd);
    auto published_recovery = service.RecoverPendingTransactions("backup-ref", location, "target-ref", 7);
    struct stat finalized_published{};
    assert(published_recovery.ok() && published_recovery.value() &&
           stat((root + "/CrashPublished").c_str(), &finalized_published) == 0 &&
           (finalized_published.st_mode & 0777) == 0700 &&
           !Exists(published_journal_path));

    // A torn append after the initial journal record is recoverable only when
    // the matching stage is still empty; no payload is deleted on guesswork.
    const std::string empty_stage_name = ".adamz-restore-tmp-empty-crash";
    const std::string empty_journal_name = ".adamz-restore-journal-empty-crash";
    const std::string private_path = root + "/.adamz-restore-private";
    assert(mkdir((private_path + "/" + empty_stage_name).c_str(), 0700) == 0);
    TestRestoreJournalRecord empty_journal{};
    std::memcpy(empty_journal.magic, "ADMRSTJ1", 8);
    empty_journal.version = 2;
    empty_journal.target_device = static_cast<std::uint64_t>(root_identity.st_dev);
    empty_journal.target_inode = static_cast<std::uint64_t>(root_identity.st_ino);
    std::strcpy(empty_journal.filesystem_identity, "test-filesystem-identity");
    std::strcpy(empty_journal.stage_name, empty_stage_name.c_str());
    std::strcpy(empty_journal.final_name, "NeverPublished");
    empty_journal.checksum = TestJournalChecksum(empty_journal);
    const int empty_journal_fd = open((private_path + "/" + empty_journal_name).c_str(),
        O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    assert(empty_journal_fd >= 0);
    assert(write(empty_journal_fd, &empty_journal, sizeof(empty_journal)) ==
           static_cast<ssize_t>(sizeof(empty_journal)));
    assert(write(empty_journal_fd, &empty_journal, 17) == 17);
    assert(fsync(empty_journal_fd) == 0);
    close(empty_journal_fd);
    auto torn_journal_recovery = service.RecoverPendingTransactions("backup-ref", location, "target-ref", 7);
    assert(torn_journal_recovery.ok() && torn_journal_recovery.value() &&
           !Exists(private_path + "/" + empty_stage_name) &&
           !Exists(private_path + "/" + empty_journal_name));

    // A plausible prefix and private mode do not prove ownership. Preserve
    // unknown stale stages rather than recursively deleting user data.
    const std::string stale = (root + "/.adamz-restore-private") + "/.adamz-restore-tmp-stale";
    assert(mkdir(stale.c_str(), 0700) == 0);
    assert(symlink("/tmp", (stale + "/escape").c_str()) == 0);
    const int approvals_before_stale_scan = approvals.calls;
    auto stale_recovered = service.Restore("backup-ref", location, "target-ref", 7,
        "Restored", {"docs"}, "one-time-approval");
    assert(!stale_recovered.ok() &&
           stale_recovered.error().code == core::ErrorCode::kRecoveryRequired &&
           Exists(stale) && HasStaging(root + "/.adamz-restore-private") &&
           approvals.calls == approvals_before_stale_scan);
    assert(unlink((stale + "/escape").c_str()) == 0);
    assert(rmdir(stale.c_str()) == 0);

    // Unknown special files are never deleted during stale-stage cleanup.
    const std::string special_stale = (root + "/.adamz-restore-private") + "/.adamz-restore-tmp-special";
    assert(mkdir(special_stale.c_str(), 0700) == 0);
    assert(mkfifo((special_stale + "/do-not-delete").c_str(), 0600) == 0);
    const int approvals_before_special_scan = approvals.calls;
    auto special_recovery = service.Restore("backup-ref", location, "target-ref", 7,
        "Restored", {"docs"}, "one-time-approval");
    assert(!special_recovery.ok() && Exists(special_stale) &&
           approvals.calls == approvals_before_special_scan);
    struct stat special_status {};
    assert(lstat((special_stale + "/do-not-delete").c_str(), &special_status) == 0 &&
           S_ISFIFO(special_status.st_mode));
    assert(unlink((special_stale + "/do-not-delete").c_str()) == 0);
    assert(rmdir(special_stale.c_str()) == 0);

    // Any unrecognized entry in the dedicated namespace blocks new restores.
    const std::string unexpected_entry = (root + "/.adamz-restore-private") + "/unexpected";
    const int unexpected_fd = open(unexpected_entry.c_str(),
        O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    assert(unexpected_fd >= 0 && write(unexpected_fd, "x", 1) == 1);
    close(unexpected_fd);
    const int approvals_before_unexpected = approvals.calls;
    auto unexpected_recovery = service.Restore("backup-ref", location, "target-ref", 7,
        "UnexpectedEntry", {"docs"}, "one-time-approval");
    assert(!unexpected_recovery.ok() &&
           unexpected_recovery.error().code == core::ErrorCode::kRecoveryRequired &&
           approvals.calls == approvals_before_unexpected && Exists(unexpected_entry));
    assert(unlink(unexpected_entry.c_str()) == 0);

    // Existing targets are never overwritten, even when they are symlinks.
    assert(symlink("/tmp", (root + "/Occupied").c_str()) == 0);
    const int approvals_before_occupied = approvals.calls;
    auto occupied = service.Restore("backup-ref", location, "target-ref", 7,
                                    "Occupied", {"docs"}, "one-time-approval");
    assert(!occupied.ok() && approvals.calls == approvals_before_occupied);
    struct stat occupied_status {};
    assert(lstat((root + "/Occupied").c_str(), &occupied_status) == 0 &&
           S_ISLNK(occupied_status.st_mode));
    assert(!HasStaging(root + "/.adamz-restore-private"));
    assert(unlink((root + "/Occupied").c_str()) == 0);

    // A target from another mount incarnation is rejected before approval.
    const int approvals_before_generation = approvals.calls;
    auto wrong_generation = service.Restore("backup-ref", location, "target-ref", 8,
        "WrongGeneration", {"docs"}, "one-time-approval");
    assert(!wrong_generation.ok() && approvals.calls == approvals_before_generation);

    // A restore implementation cannot be called unless the target-specific
    // enablement policy explicitly approves the exact mount incarnation.
    enablement.allow = false;
    const int approvals_before_policy = approvals.calls;
    auto policy_denied = service.Restore("backup-ref", location, "target-ref", 7,
        "PolicyDenied", {"docs"}, "one-time-approval");
    assert(!policy_denied.ok() && approvals.calls == approvals_before_policy &&
           !Exists(root + "/PolicyDenied") && !HasStaging(root + "/.adamz-restore-private"));
    enablement.allow = true;

    // Approval denial leaves no staging tree or published output.
    approvals.allow = false;
    auto denied = service.Restore("backup-ref", location, "target-ref", 7,
        "Denied", {"docs"}, "one-time-approval");
    assert(!denied.ok() && !Exists(root + "/Denied") && !HasStaging(root + "/.adamz-restore-private"));
    approvals.allow = true;

    // The archive must verify before approval and before any target mutation.
    archive.verified = false;
    const int approvals_before_verify = approvals.calls;
    auto bad_archive = service.Restore("backup-ref", location, "target-ref", 7,
        "BadArchive", {"docs"}, "one-time-approval");
    assert(!bad_archive.ok() && approvals.calls == approvals_before_verify);
    assert(!Exists(root + "/BadArchive") && !HasStaging(root + "/.adamz-restore-private"));
    archive.verified = true;

    // Re-check each streamed file against the manifest after archive Verify.
    archive.corrupt_read = true;
    auto corrupt = service.Restore("backup-ref", location, "target-ref", 7,
        "Corrupt", {"docs"}, "one-time-approval");
    assert(!corrupt.ok() && !Exists(root + "/Corrupt") && !HasStaging(root + "/.adamz-restore-private"));
    archive.corrupt_read = false;

    // Simulated interruption/read failure must remove private staging.
    archive.fail_read = true;
    auto interrupted = service.Restore("backup-ref", location, "target-ref", 7,
        "Interrupted", {"docs"}, "one-time-approval");
    assert(!interrupted.ok() && !Exists(root + "/Interrupted") && !HasStaging(root + "/.adamz-restore-private"));
    archive.fail_read = false;

    // Case-fold collisions and traversal in a manifest are rejected pre-approval.
    auto original = archive.manifest;
    auto collision = directory;
    collision.relative_path = "DOCS";
    archive.manifest.entries.push_back(collision);
    const int approvals_before_collision = approvals.calls;
    auto bad_collision = service.Restore("backup-ref", location, "target-ref", 7,
        "Collision", {"docs"}, "one-time-approval");
    assert(!bad_collision.ok() && approvals.calls == approvals_before_collision);
    archive.manifest = original;
    archive.manifest.entries[1].relative_path = "../escape";
    auto traversal = service.Restore("backup-ref", location, "target-ref", 7,
        "Traversal", {"docs"}, "one-time-approval");
    assert(!traversal.ok() && !Exists(root + "/Traversal") && !HasStaging(root + "/.adamz-restore-private"));
    archive.manifest = original;

    auto conflicting_parent = file;
    conflicting_parent.relative_path = "docs";
    conflicting_parent.size_bytes = 0;
    conflicting_parent.content_digest = Digest("");
    archive.manifest.entries = {conflicting_parent, file};
    const int approvals_before_prefix_collision = approvals.calls;
    auto prefix_collision = service.Restore("backup-ref", location, "target-ref", 7,
        "PrefixCollision", {"docs"}, "one-time-approval");
    assert(!prefix_collision.ok() && approvals.calls == approvals_before_prefix_collision);
    archive.manifest = original;

    const int approvals_before_overlap = approvals.calls;
    auto overlapping_selection = service.Restore("backup-ref", location, "target-ref", 7,
        "Overlap", {"docs", "docs/hello.txt"}, "one-time-approval");
    assert(!overlapping_selection.ok() && approvals.calls == approvals_before_overlap);

    archive.manifest.entries.push_back(file);
    const int approvals_before_duplicate = approvals.calls;
    auto duplicate_path = service.Restore("backup-ref", location, "target-ref", 7,
        "DuplicatePath", {"docs"}, "one-time-approval");
    assert(!duplicate_path.ok() && approvals.calls == approvals_before_duplicate);
    archive.manifest = original;

    // The production authorization adapter shares an exact scope builder
    // with the trusted UI and consumes each registered grant only once.
    PresenceVerifier presence;
    MonotonicClock monotonic_clock;
    security::AuthorizationRegistry registry(presence, monotonic_clock);
    backup::AuthorizationFileRestoreApprovalGate authorization_gate(registry, digests);
    const std::string manifest_fingerprint(64, 'a');
    auto approval_scope = authorization_gate.BuildApprovalScope(
        "backup-ref", manifest_fingerprint, "target-ref", 7, "Restored", {"docs"});
    assert(approval_scope.ok());
    approval_scope.value().expires_at_monotonic_seconds = 200;
    auto registered = registry.RegisterApproval(
        "restore-grant", approval_scope.value(), "presence-evidence");
    assert(registered.ok() && registered.value() && presence.calls == 1);
    auto consumed = authorization_gate.ConsumeRestoreApproval(
        "restore-grant", "backup-ref", manifest_fingerprint, "target-ref", 7,
        "Restored", {"docs"});
    assert(consumed.ok() && consumed.value());
    auto replay = authorization_gate.ConsumeRestoreApproval(
        "restore-grant", "backup-ref", manifest_fingerprint, "target-ref", 7,
        "Restored", {"docs"});
    assert(!replay.ok());

    auto mismatched_scope = authorization_gate.BuildApprovalScope(
        "backup-ref", manifest_fingerprint, "other-target", 7, "Restored", {"docs"});
    assert(mismatched_scope.ok());
    mismatched_scope.value().expires_at_monotonic_seconds = 200;
    assert(registry.RegisterApproval(
        "wrong-target-grant", mismatched_scope.value(), "presence-evidence").ok());
    auto wrong_target = authorization_gate.ConsumeRestoreApproval(
        "wrong-target-grant", "backup-ref", manifest_fingerprint, "target-ref", 7,
        "Restored", {"docs"});
    assert(!wrong_target.ok());

    // End-to-end trusted authorization uses the exact manifest fingerprint
    // computed by the restore service, not a caller-supplied UI boolean.
    archive.manifest = original;
    auto actual_fingerprint =
        backup::ComputeFileRestoreManifestFingerprint(archive.manifest, digests);
    assert(actual_fingerprint.ok());
    auto actual_scope = authorization_gate.BuildApprovalScope(
        "backup-ref", actual_fingerprint.value(), "target-ref", 7,
        "AuthorizedRestore", {"docs"});
    assert(actual_scope.ok());
    actual_scope.value().expires_at_monotonic_seconds = 200;
    assert(registry.RegisterApproval(
        "restore-grant-integration", actual_scope.value(), "presence-evidence").ok());
    backup::PosixFileRestoreService authorized_service(
        directories, staging, tokens, archive, digests, authorization_gate, enablement);
    auto authorized_restore = authorized_service.Restore(
        "backup-ref", location, "target-ref", 7,
        "AuthorizedRestore", {"docs"}, "restore-grant-integration");
    assert(authorized_restore.ok() && authorized_restore.value() == "AuthorizedRestore");
    assert(ReadFile(root + "/AuthorizedRestore/docs/hello.txt") == "hello");
    auto authorized_replay = authorized_service.Restore(
        "backup-ref", location, "target-ref", 7,
        "AuthorizedRestore", {"docs"}, "restore-grant-integration");
    assert(!authorized_replay.ok());
    assert(unlink((root + "/AuthorizedRestore/docs/hello.txt").c_str()) == 0);
    assert(rmdir((root + "/AuthorizedRestore/docs").c_str()) == 0);
    assert(rmdir((root + "/AuthorizedRestore").c_str()) == 0);

    assert(rmdir((root + "/.adamz-restore-private").c_str()) == 0);
    RemoveTree(root);
    return 0;
}
