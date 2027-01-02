// Transaction & Crash-Recovery Auditor for Adamz Recovery.
// Tests atomic staging, crash recovery after SIGKILL at every phase, ENOSPC/EIO/
// EINTR/EACCES, short reads/writes, lock contention, corrupted metadata/journals,
// replay protection, failed rollback, and StartupGatedBackupArchiveStore semantics.

#include "adamz/backup/backup_archive_startup_recovery.h"
#include "adamz/core/operation_journal.h"
#include "adamz/diagnostics/posix_rom_diagnostic_spool.h"
#include "adamz/diagnostics/rom_diagnostic_record.h"
#include "adamz_audit/audit_report.h"
#include "adamz_audit/fault_injection.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdint>
#include <iostream>
#include <map>
#include <string>
#include <vector>

using adamz::backup::BackupArchiveStartupRecovery;
using adamz::backup::BackupManifest;
using adamz::backup::IBackupArchiveStartupRecovery;
using adamz::backup::IBackupArchiveStore;
using adamz::backup::StartupGatedBackupArchiveStore;
using adamz::core::Error;
using adamz::core::ErrorCode;
using adamz::core::OperationJournal;
using adamz::core::OperationJournalEvent;
using adamz::core::OperationState;
using adamz::core::Result;
using adamz::diagnostics::PosixRomDiagnosticSpool;
using adamz::diagnostics::RomDiagnosticRecord;
using adamz::diagnostics::RomDiagnosticRecordCodec;
using adamz::diagnostics::RomDiagnosticRecordType;
using namespace adamz_audit;

namespace {

// Atomic staged transactional file publisher with fault-injection hooks.
// Writes to an owner-private temp file, fsyncs, atomically renames into place,
// and fsyncs the parent directory.
bool AtomicPublishTransaction(int dir_fd, const std::string& final_name,
                              const std::vector<std::uint8_t>& data,
                              FaultInjector& injector, bool crash_after_stage = false,
                              bool crash_after_write = false,
                              bool crash_after_fsync = false) {
    const std::string tmp_name = ".staging." + final_name + "." + std::to_string(getpid());
    if (crash_after_stage) {
        int fd = openat(dir_fd, tmp_name.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd >= 0) close(fd);
        SimulateCrashNow(true);
    }

    int fd = openat(dir_fd, tmp_name.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return false;

    std::size_t off = 0;
    bool ok = true;
    while (off < data.size()) {
        ssize_t n = InjectableWrite(injector, "tx_write", fd, data.data() + off, data.size() - off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            ok = false;
            break;
        }
        off += static_cast<std::size_t>(n);
        if (crash_after_write) {
            SimulateCrashNow(true);
        }
    }
    if (ok && InjectableFsync(injector, "tx_fsync", fd) != 0) {
        ok = false;
    }
    if (ok && crash_after_fsync) {
        SimulateCrashNow(true);
    }
    if (close(fd) != 0) ok = false;
    if (!ok) {
        (void)unlinkat(dir_fd, tmp_name.c_str(), 0);
        return false;
    }
    if (renameat(dir_fd, tmp_name.c_str(), dir_fd, final_name.c_str()) != 0) {
        (void)unlinkat(dir_fd, tmp_name.c_str(), 0);
        return false;
    }
    (void)fsync(dir_fd);
    return true;
}

// Deliberately vulnerable non-atomic writer (truncates live target in place!).
bool VulnerableInPlaceWrite(int dir_fd, const std::string& final_name,
                            const std::vector<std::uint8_t>& data,
                            FaultInjector& injector) {
    int fd = openat(dir_fd, final_name.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return false;
    const ssize_t n = InjectableWrite(injector, "vuln_write", fd, data.data(), data.size());
    close(fd);
    return n == static_cast<ssize_t>(data.size());
}

// Stub archive store & startup recovery adapter to audit StartupGatedBackupArchiveStore.
class StubArchiveStore final : public IBackupArchiveStore {
public:
    Result<std::string> Begin(const std::string& dest, const std::string&, std::uint64_t) override {
        if (fail_begin) {
            return Result<std::string>::Failure(Error{ErrorCode::kIoFailure, "begin failed", "", false, false});
        }
        const std::string tx = "tx-" + dest + "-" + std::to_string(++counter);
        active[tx] = dest;
        return Result<std::string>::Success(tx);
    }
    Result<bool> WriteChunk(const std::string& tx, const std::string&, std::uint64_t,
                            const std::vector<std::uint8_t>&) override {
        if (active.find(tx) == active.end()) {
            return Result<bool>::Failure(Error{ErrorCode::kInvalidArgument, "unknown tx", "", false, false});
        }
        return Result<bool>::Success(true);
    }
    Result<std::string> Commit(const std::string& tx, const BackupManifest&) override {
        if (active.find(tx) == active.end()) {
            return Result<std::string>::Failure(Error{ErrorCode::kInvalidArgument, "unknown tx", "", false, false});
        }
        active.erase(tx);
        return Result<std::string>::Success("bkp-" + tx);
    }
    Result<bool> Abort(const std::string& tx) override {
        aborted.push_back(tx);
        const bool existed = active.erase(tx) > 0;
        return Result<bool>::Success(existed);
    }
    Result<BackupManifest> LoadManifest(const std::string&) override {
        return Result<BackupManifest>::Failure(Error{ErrorCode::kTargetNotFound, "none", "", false, false});
    }
    Result<std::vector<std::uint8_t>> ReadChunk(const std::string&, const std::string&,
                                                 std::uint64_t, std::uint32_t) override {
        return Result<std::vector<std::uint8_t>>::Failure(Error{ErrorCode::kTargetNotFound, "none", "", false, false});
    }

    int counter{0};
    bool fail_begin{false};
    std::map<std::string, std::string> active;
    std::vector<std::string> aborted;
};

class StubStartupRecovery final : public IBackupArchiveStartupRecovery {
public:
    Result<std::uint32_t> RecoverStaleTransactions(const std::string&) override {
        if (fail_recovery) {
            return Result<std::uint32_t>::Failure(
                Error{ErrorCode::kRecoveryRequired, "simulated recovery failure", "", false, true});
        }
        return Result<std::uint32_t>::Success(cleaned_count);
    }
    bool fail_recovery{false};
    std::uint32_t cleaned_count{2};
};

RomDiagnosticRecord MakeRecord(const std::string& id, std::uint64_t seq, const std::string& body) {
    RomDiagnosticRecord r;
    r.schema_version = 1;
    r.type = RomDiagnosticRecordType::kBootStart;
    r.record_id = id;
    r.timestamp_unix_ms = 1700000200000ULL + seq;
    r.monotonic_elapsed_ms = 1000ULL + seq;
    r.rom_install_id = "tx-install-0001";
    r.rom_fingerprint = "adamz/audit/tx:12/TEST/1:userdebug/test-keys";
    r.boot_session_id = "tx-boot-0001";
    r.sequence = seq;
    r.source = "tx-audit";
    r.payload.assign(body.begin(), body.end());
    return r;
}

std::string ReadText(int dir_fd, const std::string& name) {
    std::vector<std::uint8_t> bytes;
    if (!ReadFileAt(dir_fd, name, &bytes)) return "";
    return std::string(bytes.begin(), bytes.end());
}

}  // namespace

int main(int argc, char** argv) {
    std::string json_out = argc > 1 ? argv[1] : "tx_audit_findings.json";
    FindingCollector collector("transaction_recovery_auditor");
    ScopedTempDir sandbox("adamz-tx-audit-");

    const std::string kOriginal = "COMMITTED-USER-DATA-v1-DO-NOT-CORRUPT";
    const std::vector<std::uint8_t> kUpdated(64, 'U');

    // 1. Process termination (SIGKILL) during every transaction phase.
    {
        const int dir_fd = sandbox.MakeSubDir("kill_phases", 0700);
        WriteTextFileAt(dir_fd, "live.dat", kOriginal, 0600);
        bool all_safe = true;
        for (int phase = 0; phase < 3; ++phase) {
            FaultInjector inj;
            const auto res = RunWithForkedTermination([&]() {
                (void)AtomicPublishTransaction(
                    dir_fd, "live.dat", kUpdated, inj,
                    phase == 0, phase == 1, phase == 2);
            });
            const bool was_killed = res.killed_by_signal;
            const bool live_intact = (ReadText(dir_fd, "live.dat") == kOriginal);
            if (!was_killed || !live_intact) {
                all_safe = false;
            }
        }
        close(dir_fd);
        collector.Check(
            all_safe, "TX-SIGKILL-001", "critical",
            "tools/security-audit/src/transaction_recovery_auditor.cpp", "AtomicPublishTransaction",
            "SIGKILL across staging, mid-write, and pre-rename phases preserved original committed data.",
            "Fork child and SIGKILL at phase 0 (after stage), phase 1 (mid-write), phase 2 (after fsync).",
            "Always stage to a private temp inode, fsync, and publish atomically via renameat().",
            "transaction_recovery_auditor:TX-SIGKILL-001");
    }

    // 2. ENOSPC / EIO / EACCES / EINTR / short-write fault injection.
    {
        const int dir_fd = sandbox.MakeSubDir("io_faults", 0700);
        WriteTextFileAt(dir_fd, "live.dat", kOriginal, 0600);

        // ENOSPC mid-write must fail and preserve original data.
        {
            FaultInjector inj;
            inj.AddRule("tx_write", FaultRule{FaultKind::kNoSpace, 1, 1, 0, ENOSPC, "disk full"});
            const bool ok = AtomicPublishTransaction(dir_fd, "live.dat", kUpdated, inj);
            collector.Check(
                !ok && inj.TotalTriggersFor("tx_write") == 1 && ReadText(dir_fd, "live.dat") == kOriginal,
                "TX-ENOSPC-001", "critical",
                "tools/security-audit/include/adamz_audit/fault_injection.h", "AtomicPublishTransaction",
                "ENOSPC aborted publication, fired fault hook, and left committed data untouched.",
                "Inject ENOSPC on first tx_write call during staged transaction.",
                "Clean up staging file on write/fsync failure; never mark partial transaction committed.",
                "transaction_recovery_auditor:TX-ENOSPC-001");
        }

        // EIO on fsync must fail closed and preserve original data.
        {
            FaultInjector inj;
            inj.AddRule("tx_fsync", FaultRule{FaultKind::kIoError, 1, 1, 0, EIO, "fsync io error"});
            const bool ok = AtomicPublishTransaction(dir_fd, "live.dat", kUpdated, inj);
            collector.Check(
                !ok && inj.TotalTriggersFor("tx_fsync") == 1 && ReadText(dir_fd, "live.dat") == kOriginal,
                "TX-EIO-001", "critical",
                "tools/security-audit/include/adamz_audit/fault_injection.h", "AtomicPublishTransaction",
                "EIO on fsync prevented publishing un-durable data and kept original committed data intact.",
                "Inject EIO on tx_fsync before renameat().",
                "Check fsync() return value and abort before publication on any error.",
                "transaction_recovery_auditor:TX-EIO-001");
        }

        // EINTR + short-write must retry and complete cleanly with exact bytes.
        {
            FaultInjector inj;
            inj.AddRule("tx_write", FaultRule{FaultKind::kInterrupted, 1, 1, 0, EINTR, "transient signal"});
            inj.AddRule("tx_write", FaultRule{FaultKind::kShortWrite, 2, 1, 7, 0, "short write"});
            const bool ok = AtomicPublishTransaction(dir_fd, "live_retry.dat", kUpdated, inj);
            const std::string got = ReadText(dir_fd, "live_retry.dat");
            collector.Check(
                ok && inj.TotalTriggersFor("tx_write") == 2 && got == std::string(kUpdated.begin(), kUpdated.end()),
                "TX-RETRY-001", "high",
                "tools/security-audit/include/adamz_audit/fault_injection.h", "InjectableWrite",
                "Transient EINTR and 7-byte short write both retried cleanly to publish exact bytes.",
                "Inject EINTR on call 1 and 7-byte short write on call 2 during 64-byte write.",
                "Loop write()/read() handling EINTR and partial byte counts.",
                "transaction_recovery_auditor:TX-RETRY-001");
        }

        // Negative fixture: vulnerable in-place writer MUST be detected destroying data on ENOSPC.
        {
            WriteTextFileAt(dir_fd, "vuln.dat", kOriginal, 0600);
            FaultInjector inj;
            inj.AddRule("vuln_write", FaultRule{FaultKind::kNoSpace, 1, 1, 0, ENOSPC, "disk full"});
            const bool ok = VulnerableInPlaceWrite(dir_fd, "vuln.dat", kUpdated, inj);
            const bool data_destroyed = (!ok && ReadText(dir_fd, "vuln.dat") != kOriginal);
            collector.RecordFixtureDetection(
                data_destroyed, "TX-FIXTURE-INPLACE-001",
                "tools/security-audit/src/transaction_recovery_auditor.cpp",
                "non-atomic O_TRUNC in-place write losing live data on ENOSPC",
                "VulnerableInPlaceWrite() truncated vuln.dat before write failed with ENOSPC.",
                "transaction_recovery_auditor:TX-FIXTURE-INPLACE-001");
        }
        close(dir_fd);
    }

    // 3. Corrupted metadata / torn write / short read / CRC validation in real AZDR codec & spool.
    {
        const auto rec = MakeRecord("tx-rec-0001", 1, "valid-diagnostic-payload");
        std::vector<std::uint8_t> encoded;
        const bool enc_ok = RomDiagnosticRecordCodec::Encode(rec, &encoded);

        RomDiagnosticRecord decoded;
        const bool flip_rejected = !RomDiagnosticRecordCodec::Decode(
            CorruptBytes(encoded, CorruptionMode::kFlipBit, encoded.size() / 2).data(), encoded.size(), &decoded);
        const auto trunc = CorruptBytes(encoded, CorruptionMode::kTruncateHalf);
        const bool trunc_rejected = !RomDiagnosticRecordCodec::Decode(trunc.data(), trunc.size(), &decoded);
        const auto bad_magic = CorruptBytes(encoded, CorruptionMode::kOverwriteMagic);
        const bool magic_rejected = !RomDiagnosticRecordCodec::Decode(bad_magic.data(), bad_magic.size(), &decoded);
        const auto zeroed = CorruptBytes(encoded, CorruptionMode::kZeroFill);
        const bool zero_rejected = !RomDiagnosticRecordCodec::Decode(zeroed.data(), zeroed.size(), &decoded);
        const auto overflow = CorruptBytes(encoded, CorruptionMode::kLengthOverflow, 8);
        const bool overflow_rejected = !RomDiagnosticRecordCodec::Decode(overflow.data(), overflow.size(), &decoded);

        collector.Check(
            enc_ok && flip_rejected && trunc_rejected && magic_rejected && zero_rejected && overflow_rejected,
            "TX-CORRUPT-CODEC-001", "critical",
            "platform/adamz/diagnostics/src/rom_diagnostic_record.cpp", "RomDiagnosticRecordCodec::Decode",
            "Codec rejected bit-flip, truncated, bad-magic, zero-filled, and length-overflow records.",
            "Encode valid AZDR record and mutate via all 5 CorruptionMode variants.",
            "Validate magic, version, bounded lengths, and checksum before returning decoded data.",
            "transaction_recovery_auditor:TX-CORRUPT-CODEC-001");

        // Short-read fault check via InjectableRead.
        const int sr_fd = sandbox.MakeSubDir("short_read", 0700);
        WriteFileAt(sr_fd, "enc.azdr", encoded, 0600);
        FaultInjector inj;
        inj.AddRule("tx_read", FaultRule{FaultKind::kShortRead, 1, 1, 5, 0, "short read"});
        int rfd = openat(sr_fd, "enc.azdr", O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        std::vector<std::uint8_t> buf(encoded.size(), 0);
        std::size_t got = 0;
        while (rfd >= 0 && got < buf.size()) {
            ssize_t n = InjectableRead(inj, "tx_read", rfd, buf.data() + got, buf.size() - got);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            got += static_cast<std::size_t>(n);
        }
        if (rfd >= 0) close(rfd);
        close(sr_fd);
        collector.Check(
            inj.TotalTriggersFor("tx_read") == 1 && got == encoded.size() && buf == encoded,
            "TX-SHORTREAD-001", "medium",
            "tools/security-audit/include/adamz_audit/fault_injection.h", "InjectableRead",
            "Short-read fault hook fired and loop reassembled exact record bytes.",
            "Inject 5-byte short read on first read() call of encoded AZDR record.",
            "Always loop read() until EOF or full expected byte count.",
            "transaction_recovery_auditor:TX-SHORTREAD-001");
    }

    // 4. OperationJournal integrity, duplicate/replay & rollback sequence checks.
    {
        OperationJournal journal;
        OperationJournalEvent ev1{};
        ev1.timestamp_unix_seconds = 1000;
        ev1.operation_id = "op-1";
        ev1.actor_id = "core";
        ev1.event_type = "begin";
        ev1.state = OperationState::kRunning;
        const bool append1 = journal.Append(ev1).ok();

        // Backwards timestamp must be rejected.
        OperationJournalEvent ev_back = ev1;
        ev_back.timestamp_unix_seconds = 900;
        const bool back_rejected = !journal.Append(ev_back).ok();

        OperationJournalEvent ev2 = ev1;
        ev2.timestamp_unix_seconds = 1005;
        ev2.event_type = "commit";
        ev2.state = OperationState::kSucceeded;
        const bool append2 = journal.Append(ev2).ok();
        const auto integrity = journal.VerifySequence();

        collector.Check(
            append1 && back_rejected && append2 && integrity.valid && integrity.event_count == 2,
            "TX-JOURNAL-001", "high",
            "platform/adamz/core/src/operation_journal.cpp", "OperationJournal",
            "Journal enforces monotonic per-operation timestamps and contiguous sequence integrity.",
            "Append event at t=1000, attempt backwards event at t=900, append commit at t=1005, verify sequence.",
            "Persist journal with CRC/checksum and monotonic sequence numbers for crash recovery.",
            "transaction_recovery_auditor:TX-JOURNAL-001");
    }

    // 5. Duplicate and replayed spool operations + torn record fail-closed.
    {
        const int sp_fd = sandbox.MakeSubDir("spool_replay", 0700);
        close(sp_fd);
        const std::string sp_path = sandbox.Join("spool_replay");
        PosixRomDiagnosticSpool spool(sp_path);
        const bool init_ok = spool.Initialize();
        const auto r1 = MakeRecord("dup-id-0001", 1, "first-body");
        const auto r1_conflict = MakeRecord("dup-id-0001", 1, "tampered-body");
        const bool first_ok = init_ok && spool.Append(r1);
        const bool idempotent_ok = spool.Append(r1);          // byte-identical replay allowed
        const bool conflict_rejected = !spool.Append(r1_conflict); // conflicting reuse MUST fail

        // Simulate power loss leaving a torn .azdr record; ReadAll must fail closed.
        const int sfd = open(sp_path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        bool linkat_supported = false;
        if (sfd >= 0) {
            WriteTextFileAt(sfd, ".lk-a", "p", 0600);
            linkat_supported = (linkat(sfd, ".lk-a", sfd, ".lk-b", 0) == 0);
            (void)unlinkat(sfd, ".lk-b", 0);
            (void)unlinkat(sfd, ".lk-a", 0);
            WriteTextFileAt(sfd, "torn.azdr", "AZDR\x01\x00trunc", 0600);
            close(sfd);
        }
        std::vector<RomDiagnosticRecord> all;
        const bool torn_failed_closed = !spool.ReadAll(&all) && all.empty();

        if (!linkat_supported && !first_ok) {
            collector.RecordUnverified(
                "TX-REPLAY-TORN-001", "critical",
                "platform/adamz/diagnostics/src/posix_rom_diagnostic_spool.cpp", "PosixRomDiagnosticSpool",
                "Unverified on this host: kernel/SELinux denied linkat() used by spool publish; torn ReadAll fail-closed=" +
                    std::string(torn_failed_closed ? "true" : "false") + ".",
                "Append r1 twice, append tampered r1 with same ID, then plant truncated torn.azdr and call ReadAll().",
                "Re-run on Linux x86_64 CI runner or target kernel with linkat() permitted.",
                "transaction_recovery_auditor:TX-REPLAY-TORN-001");
        } else {
            collector.Check(
                first_ok && idempotent_ok && conflict_rejected && torn_failed_closed,
                "TX-REPLAY-TORN-001", "critical",
                "platform/adamz/diagnostics/src/posix_rom_diagnostic_spool.cpp", "PosixRomDiagnosticSpool",
                "Spool allows idempotent replay, rejects conflicting duplicate ID, and fails closed on torn record.",
                "Append r1 twice, append tampered r1 with same ID, then plant truncated torn.azdr and call ReadAll().",
                "Keep atomic staging + CRC validation on every spool record read.",
                "transaction_recovery_auditor:TX-REPLAY-TORN-001");
        }
    }

    // 6. Startup recovery gate & failed rollback/unmount handling (real StartupGatedBackupArchiveStore).
    {
        StubArchiveStore raw_store;
        StubStartupRecovery recovery_adapter;
        BackupArchiveStartupRecovery gate(recovery_adapter);
        StartupGatedBackupArchiveStore store(raw_store, gate);

        // Before recovery: Begin MUST fail closed.
        const bool blocked_before_recover = !store.Begin("dest-a", "hw-1", 1).ok();

        // Failed recovery: destination MUST stay NOT ready (fail closed).
        recovery_adapter.fail_recovery = true;
        const bool failed_recover_denied = !store.RecoverDestination("dest-a").ok();
        const bool still_blocked = !store.Begin("dest-a", "hw-1", 1).ok();

        // Successful recovery after reboot: Begin allowed, then Invalidate aborts active tx.
        recovery_adapter.fail_recovery = false;
        const bool recovered_ok = store.RecoverDestination("dest-a").ok();
        const auto tx = store.Begin("dest-a", "hw-1", 1);
        const bool begin_ok = tx.ok() && !tx.value().empty();
        const bool inv_ok = begin_ok && store.InvalidateDestination("dest-a").ok();
        const bool active_aborted = raw_store.active.empty() && !raw_store.aborted.empty();
        const bool blocked_after_inv = !store.Begin("dest-a", "hw-1", 1).ok();

        collector.Check(
            blocked_before_recover && failed_recover_denied && still_blocked &&
                recovered_ok && begin_ok && inv_ok && active_aborted && blocked_after_inv,
            "TX-STARTUP-GATE-001", "critical",
            "platform/adamz/backup/src/backup_archive_startup_recovery.cpp", "StartupGatedBackupArchiveStore",
            "Archive store blocks writes before recovery, stays gated on failed recovery, and aborts active tx on unmount.",
            "Test Begin() before recovery, after failed recovery, after success, then InvalidateDestination().",
            "Never bypass StartupGatedBackupArchiveStore when mounting or unmounting backup destinations.",
            "transaction_recovery_auditor:TX-STARTUP-GATE-001");
    }

    // 7. Cross-process lock contention (flock).
    {
        const std::string lock_path = sandbox.Join("tx.lock");
        LockContentionGuard holder(lock_path);
        const int fd = open(lock_path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
        const bool blocked_while_held = holder.is_locked() && fd >= 0 &&
            flock(fd, LOCK_EX | LOCK_NB) != 0 && (errno == EWOULDBLOCK || errno == EAGAIN);
        holder.Release();
        const bool acquired_after_release = fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0;
        if (fd >= 0) close(fd);
        collector.Check(
            blocked_while_held && acquired_after_release,
            "TX-LOCK-001", "high",
            "tools/security-audit/include/adamz_audit/fault_injection.h", "LockContentionGuard",
            "Cross-process flock contention reliably blocked concurrent writer and released cleanly.",
            "Hold LOCK_EX in forked child, verify LOCK_EX|LOCK_NB returns EWOULDBLOCK, release, re-acquire.",
            "Always serialize durable writers with non-blocking or bounded-timeout flock(2).",
            "transaction_recovery_auditor:TX-LOCK-001");
    }

    // 8. Directory removal / EACCES fault check.
    {
        const int rem_fd = sandbox.MakeSubDir("removable", 0700);
        WriteTextFileAt(rem_fd, "keep.dat", kOriginal, 0600);
        FaultInjector inj;
        inj.AddRule("tx_write", FaultRule{FaultKind::kAccessDenied, 1, 1, 0, EACCES, "read-only/denied"});
        const bool eacces_failed = !AtomicPublishTransaction(rem_fd, "keep.dat", kUpdated, inj);
        const bool intact = (ReadText(rem_fd, "keep.dat") == kOriginal);
        close(rem_fd);
        collector.Check(
            eacces_failed && intact && inj.TotalTriggersFor("tx_write") == 1,
            "TX-EACCES-001", "high",
            "tools/security-audit/include/adamz_audit/fault_injection.h", "AtomicPublishTransaction",
            "EACCES fault aborted cleanly and preserved existing committed file.",
            "Inject EACCES on tx_write while publishing over keep.dat.",
            "Fail closed on EACCES/EROFS without leaving partial artifacts behind.",
            "transaction_recovery_auditor:TX-EACCES-001");
    }

    collector.PrintSummary();
    if (!collector.WriteJson(json_out)) {
        std::cerr << "ERROR: failed to write " << json_out << "\n";
        return 2;
    }
    return collector.confirmed_critical() > 0 ? 1 : 0;
}
