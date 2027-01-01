#include "adamz/backup/backup_archive_startup_recovery.h"

#include <cstdlib>
#include <iostream>
#include <stdexcept>

using namespace adamz::backup;
namespace core = adamz::core;
namespace {
void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
class Recovery final : public IBackupArchiveStartupRecovery {
public:
    core::Result<std::uint32_t> RecoverStaleTransactions(
        const std::string& destination) override {
        ++calls;
        last_destination = destination;
        if (throw_recovery) throw std::runtime_error("injected recovery failure");
        if (!succeed) return core::Result<std::uint32_t>::Failure(
            {core::ErrorCode::kIoFailure, "fixture recovery failure", "", false, false});
        return core::Result<std::uint32_t>::Success(removed);
    }
    bool succeed{true};
    bool throw_recovery{false};
    std::uint32_t removed{2};
    int calls{0};
    std::string last_destination;
};
class Archive final : public IBackupArchiveStore {
public:
    core::Result<std::string> Begin(const std::string& destination,
        const std::string&, std::uint64_t) override {
        ++begin_calls; last_destination = destination;
        if (throw_begin) throw std::runtime_error("injected begin failure");
        return core::Result<std::string>::Success("txn:1");
    }
    core::Result<bool> WriteChunk(const std::string&, const std::string&,
        std::uint64_t, const std::vector<std::uint8_t>&) override {
        ++write_calls;
        if (throw_write) throw std::runtime_error("injected write failure");
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> Commit(const std::string&,
        const BackupManifest&) override {
        ++commit_calls;
        if (throw_commit) throw std::runtime_error("injected commit failure");
        return core::Result<std::string>::Success("backup:1");
    }
    core::Result<bool> Abort(const std::string&) override {
        ++abort_calls;
        if (throw_abort) throw std::runtime_error("injected abort failure");
        if (abort_returns_false) return core::Result<bool>::Success(false);
        return core::Result<bool>::Success(true);
    }
    core::Result<BackupManifest> LoadManifest(const std::string&) override {
        return core::Result<BackupManifest>::Success({});
    }
    core::Result<std::vector<std::uint8_t>> ReadChunk(const std::string&,
        const std::string&, std::uint64_t, std::uint32_t) override {
        return core::Result<std::vector<std::uint8_t>>::Success({});
    }
    int begin_calls{0};
    bool throw_begin{false};
    int write_calls{0};
    bool throw_write{false};
    int commit_calls{0};
    bool throw_commit{false};
    int abort_calls{0};
    bool throw_abort{false};
    bool abort_returns_false{false};
    std::string last_destination;
};
}
int main() {
    Recovery recovery;
    BackupArchiveStartupRecovery gate(recovery);
    Archive archive;
    StartupGatedBackupArchiveStore gated(archive, gate);

    auto denied = gated.Begin("storage:usb", "device", 4);
    Check(!denied.ok() && archive.begin_calls == 0,
          "backup creation is blocked until startup recovery succeeds");
    auto recovered = gated.RecoverDestination("storage:usb");
    Check(recovered.ok() && recovered.value() == 2 && gate.IsReady("storage:usb"),
          "successful stale-transaction recovery marks this destination ready");
    archive.throw_begin = true;
    auto begin_threw = gated.Begin("storage:usb", "device", 4);
    Check(!begin_threw.ok() &&
          begin_threw.error().code == core::ErrorCode::kRecoveryRequired &&
          !gate.IsReady("storage:usb"),
          "throwing archive Begin closes destination admission because staging outcome is unknown");
    archive.throw_begin = false;
    Check(!gated.Begin("storage:usb", "device", 4).ok() && archive.begin_calls == 1,
          "destination cannot begin again until unknown Begin state is reconciled");
    Check(gated.RecoverDestination("storage:usb").ok() && gate.IsReady("storage:usb"),
          "mount recovery reconciles a Begin call that threw without returning a transaction ID");
    auto begun = gated.Begin("storage:usb", "device", 4);
    Check(begun.ok() && archive.begin_calls == 2 &&
          archive.last_destination == "storage:usb",
          "ready destination is forwarded to the archive store");
    archive.throw_write = true;
    auto write_threw = gated.WriteChunk("txn:1", "boot", 0, {1, 2, 3});
    Check(!write_threw.ok() && write_threw.error().code == core::ErrorCode::kRecoveryRequired,
          "throwing archive write is reported as requiring transaction reconciliation");
    archive.throw_write = false;
    Check(!gated.WriteChunk("txn:1", "boot", 0, {1, 2, 3}).ok() &&
          archive.write_calls == 1 && !gate.IsReady("storage:usb"),
          "write exception closes destination admission and blocks further writes");
    Check(gated.RecoverDestination("storage:usb").ok() && gate.IsReady("storage:usb") &&
          archive.abort_calls == 1,
          "startup recovery settles the transaction after an ambiguous write");
    auto commit_transaction = gated.Begin("storage:usb", "device", 4);
    Check(commit_transaction.ok(), "new transaction begins after write recovery");
    archive.throw_commit = true;
    auto commit_threw = gated.Commit(commit_transaction.value(), {});
    Check(!commit_threw.ok() && commit_threw.error().code == core::ErrorCode::kRecoveryRequired &&
          !gate.IsReady("storage:usb"),
          "throwing archive commit closes admission because publication outcome is unknown");
    archive.throw_commit = false;
    Check(!gated.Abort("unissued:transaction").ok() && archive.abort_calls == 1,
          "unissued transaction references are rejected without calling the archive provider");
    archive.abort_returns_false = true;
    auto abort_unconfirmed = gated.Abort(commit_transaction.value());
    Check(!abort_unconfirmed.ok() &&
          abort_unconfirmed.error().code == core::ErrorCode::kRecoveryRequired &&
          !gate.IsReady("storage:usb"),
          "negative abort result is converted to recovery-required and closes admission");
    archive.abort_returns_false = false;
    archive.throw_abort = true;
    auto abort_threw = gated.InvalidateDestination("storage:usb");
    Check(!abort_threw.ok() && !gate.IsReady("storage:usb"),
          "throwing abort fails closed and leaves the transaction tracked for retry");
    archive.throw_abort = false;
    auto invalidated = gated.InvalidateDestination("storage:usb");
    Check(invalidated.ok() && invalidated.value() == 1 &&
          !gate.IsReady("storage:usb") && archive.abort_calls == 4,
          "unmount retry invalidates readiness and settles the retained transaction");
    Check(!gated.WriteChunk(commit_transaction.value(), "boot", 3, {4}).ok() &&
          archive.write_calls == 1,
          "writes are rejected after destination unmount");
    Check(!gated.Commit(commit_transaction.value(), {}).ok() && archive.commit_calls == 1,
          "commit is rejected after destination unmount");
    Check(!gated.Begin("storage:usb", "device", 4).ok() &&
          archive.begin_calls == 3,
          "remounted destination is blocked until recovery is repeated");
    auto remounted = gated.RecoverDestination("storage:usb");
    Check(remounted.ok() && gate.IsReady("storage:usb"),
          "mount lifecycle performs stale transaction recovery before enabling backups");

    // A duplicate transaction reference is ambiguous. Never abort it,
    // because that could destroy the already tracked transaction; instead
    // gate the destination until startup recovery reconciles staging.
    Recovery duplicate_recovery;
    BackupArchiveStartupRecovery duplicate_gate(duplicate_recovery);
    Archive duplicate_archive;
    StartupGatedBackupArchiveStore duplicate_store(duplicate_archive, duplicate_gate);
    Check(duplicate_store.RecoverDestination("storage:duplicate").ok(),
          "duplicate-reference fixture destination recovers before use");
    Check(duplicate_store.Begin("storage:duplicate", "device", 4).ok(),
          "first transaction reference is tracked");
    auto duplicate = duplicate_store.Begin("storage:duplicate", "device", 4);
    Check(!duplicate.ok() &&
          duplicate.error().code == core::ErrorCode::kRecoveryRequired &&
          !duplicate_gate.IsReady("storage:duplicate") &&
          !duplicate_store.WriteChunk("txn:1", "boot", 0, {1}).ok() &&
          duplicate_archive.abort_calls == 0,
          "duplicate transaction reference gates destination without aborting an ambiguous ID");
    Check(duplicate_store.RecoverDestination("storage:duplicate").ok() &&
          duplicate_gate.IsReady("storage:duplicate") &&
          duplicate_archive.abort_calls == 1,
          "startup recovery aborts the tracked transaction before reopening destination");

    // A failed repeated recovery must not preserve readiness from an
    // earlier successful mount session.
    Recovery retry_recovery;
    BackupArchiveStartupRecovery retry_gate(retry_recovery);
    Archive retry_archive;
    StartupGatedBackupArchiveStore retry_store(retry_archive, retry_gate);
    Check(retry_store.RecoverDestination("storage:retry").ok() &&
          retry_gate.IsReady("storage:retry"),
          "retry fixture initially becomes ready");
    Check(retry_store.Begin("storage:retry", "device", 4).ok(),
          "retry fixture tracks an active transaction");
    retry_archive.throw_abort = true;
    auto failed_retry = retry_store.RecoverDestination("storage:retry");
    Check(!failed_retry.ok() && !retry_gate.IsReady("storage:retry"),
          "failed recovery abort invalidates previous readiness before returning");
    retry_archive.throw_abort = false;
    Check(retry_store.RecoverDestination("storage:retry").ok() &&
          retry_gate.IsReady("storage:retry") && retry_archive.abort_calls == 2,
          "recovery retry settles retained transaction before reopening destination");

    Recovery absent_recovery;
    BackupArchiveStartupRecovery absent_gate(absent_recovery);
    Archive absent_archive;
    StartupGatedBackupArchiveStore absent_store(absent_archive, absent_gate);
    Check(absent_store.RecoverDestination("storage:absent").ok(),
          "absent-transaction fixture initially recovers");
    Check(absent_store.Begin("storage:absent", "device", 1).ok(),
          "absent-transaction fixture begins a transaction");
    absent_archive.abort_returns_false = true;
    auto absent_settled = absent_store.RecoverDestination("storage:absent");
    Check(absent_settled.ok() && absent_gate.IsReady("storage:absent") &&
          absent_archive.abort_calls == 1 && absent_recovery.calls == 2,
          "startup recovery treats provider-confirmed absent transaction as settled and reconciles stale stages");

    recovery.succeed = false;
    auto failed = gated.RecoverDestination("storage:usb");
    Check(!failed.ok() && !gate.IsReady("storage:usb"),
          "failed recovery leaves destination unavailable for new backups");
    recovery.succeed = true;
    recovery.throw_recovery = true;
    auto recovery_threw = gated.RecoverDestination("storage:usb");
    Check(!recovery_threw.ok() && !gate.IsReady("storage:usb"),
          "throwing recovery provider is contained and destination stays unavailable");
    recovery.throw_recovery = false;
    Check(!gate.RecoverDestination("../raw/path").ok(),
          "raw traversal-like references are rejected by the recovery gate");
    Check(!gate.RecoverDestination(std::string(1025, 'x')).ok(),
          "opaque references beyond the platform-wide 1024-byte bound are rejected");
    // Restore the provider after deliberately exercising a failed recovery;
    // the following assertions validate long-reference handling, not failure.
    recovery.succeed = true;
    const std::string maximum_sized_provider_reference =
        "adb-dest-v1/" + std::string(256, 'a') + "/" +
        std::string(512, 'b') + "/18446744073709551615";
    Check(maximum_sized_provider_reference.size() > 512 &&
          maximum_sized_provider_reference.size() <= 1024 &&
          gate.RecoverDestination(maximum_sized_provider_reference).ok() &&
          gate.IsReady(maximum_sized_provider_reference),
          "maximum-size canonical provider references remain usable throughout startup recovery");
    recovery.succeed = true;
    const std::string registered_reference = "adb-dest-v1/74657374/766f6c756d65/7";
    auto registered_recovery = gate.RecoverDestination(registered_reference);
    Check(registered_recovery.ok() && gate.IsReady(registered_reference),
          "generation-bound opaque provider references with validated separators are accepted");
    Check(!gate.RecoverDestination("adb-dest-v1//volume/7").ok() &&
          !gate.RecoverDestination("adb-dest-v1/../volume/7").ok(),
          "opaque references reject empty and traversal path components");

    std::cout << "Backup archive startup recovery tests passed\n";
    return 0;
}
