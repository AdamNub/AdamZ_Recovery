#include "adamz/backup/backup_archive_startup_recovery.h"

#include <cstdlib>
#include <iostream>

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
        if (!succeed) return core::Result<std::uint32_t>::Failure(
            {core::ErrorCode::kIoFailure, "fixture recovery failure", "", false, false});
        return core::Result<std::uint32_t>::Success(removed);
    }
    bool succeed{true};
    std::uint32_t removed{2};
    int calls{0};
    std::string last_destination;
};
class Archive final : public IBackupArchiveStore {
public:
    core::Result<std::string> Begin(const std::string& destination,
        const std::string&, std::uint64_t) override {
        ++begin_calls; last_destination = destination;
        return core::Result<std::string>::Success("txn:1");
    }
    core::Result<bool> WriteChunk(const std::string&, const std::string&,
        std::uint64_t, const std::vector<std::uint8_t>&) override {
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> Commit(const std::string&,
        const BackupManifest&) override {
        return core::Result<std::string>::Success("backup:1");
    }
    core::Result<bool> Abort(const std::string&) override {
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
    auto recovered = gate.RecoverDestination("storage:usb");
    Check(recovered.ok() && recovered.value() == 2 && gate.IsReady("storage:usb"),
          "successful stale-transaction recovery marks this destination ready");
    auto begun = gated.Begin("storage:usb", "device", 4);
    Check(begun.ok() && archive.begin_calls == 1 &&
          archive.last_destination == "storage:usb",
          "ready destination is forwarded to the archive store");
    Check(gate.Invalidate("storage:usb") && !gate.IsReady("storage:usb"),
          "unmount lifecycle can invalidate the destination readiness");
    Check(!gated.Begin("storage:usb", "device", 4).ok() &&
          archive.begin_calls == 1,
          "remounted destination is blocked until recovery is repeated");

    recovery.succeed = false;
    auto failed = gate.RecoverDestination("storage:usb");
    Check(!failed.ok() && !gate.IsReady("storage:usb"),
          "failed recovery leaves destination unavailable for new backups");
    Check(!gate.RecoverDestination("../raw/path").ok(),
          "raw traversal-like references are rejected by the recovery gate");
    Check(!gate.RecoverDestination(std::string(513, 'x')).ok(),
          "oversized opaque references are rejected");

    std::cout << "Backup archive startup recovery tests passed\n";
    return 0;
}
