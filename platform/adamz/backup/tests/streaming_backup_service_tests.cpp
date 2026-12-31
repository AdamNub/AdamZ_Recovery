#include <cassert>
#include <cstdint>
#include <iomanip>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "adamz/backup/streaming_backup_service.h"

namespace {
using namespace adamz;
using Bytes = std::vector<std::uint8_t>;

class FakePartitionSource final : public backup::IBackupPartitionSource {
public:
    backup::BackupDeviceSnapshot snapshot;
    std::map<std::string, Bytes> data;
    bool change_generation_on_second_snapshot{false};
    int snapshots{0};

    core::Result<backup::BackupDeviceSnapshot> Snapshot() override {
        ++snapshots;
        auto result = snapshot;
        if (change_generation_on_second_snapshot && snapshots >= 2) {
            ++result.catalog_generation;
        }
        return core::Result<backup::BackupDeviceSnapshot>::Success(result);
    }

    core::Result<Bytes> Read(const std::string& name, std::uint64_t generation,
                             std::uint64_t offset, std::uint32_t length) override {
        if (generation != snapshot.catalog_generation || !data.count(name) ||
            offset > data[name].size() || length > data[name].size() - offset) {
            return core::Result<Bytes>::Failure(
                {core::ErrorCode::kPreconditionFailed, "stale or invalid read", "", false, false});
        }
        return core::Result<Bytes>::Success(Bytes(
            data[name].begin() + static_cast<std::ptrdiff_t>(offset),
            data[name].begin() + static_cast<std::ptrdiff_t>(offset + length)));
    }
};

class FakeDigest final : public backup::IBackupDigestSession {
public:
    std::uint64_t hash{1469598103934665603ULL};
    core::Result<bool> Update(const Bytes& bytes) override {
        for (auto byte : bytes) {
            hash ^= byte;
            hash *= 1099511628211ULL;
        }
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> Finish() override {
        std::ostringstream out;
        out << std::hex << std::setfill('0') << std::setw(16) << hash;
        const auto part = out.str();
        return core::Result<std::string>::Success(part + part + part + part);
    }
};

class FakeDigestProvider final : public backup::IBackupDigestProvider {
public:
    core::Result<std::unique_ptr<backup::IBackupDigestSession>> CreateSha256() override {
        std::unique_ptr<backup::IBackupDigestSession> value(new FakeDigest());
        return core::Result<std::unique_ptr<backup::IBackupDigestSession>>::Success(std::move(value));
    }
};

class FakeArchive final : public backup::IBackupArchiveStore {
public:
    std::map<std::string, Bytes> staged;
    std::map<std::string, Bytes> committed;
    backup::BackupManifest manifest;
    bool aborted{false};
    bool committed_ok{false};
    int begin_calls{0};

    core::Result<std::string> Begin(const std::string&, const std::string&,
                                    std::uint64_t) override {
        ++begin_calls;
        staged.clear();
        aborted = false;
        committed_ok = false;
        return core::Result<std::string>::Success("txn-1");
    }
    core::Result<bool> WriteChunk(const std::string&, const std::string& name,
                                  std::uint64_t offset, const Bytes& bytes) override {
        auto& target = staged[name];
        if (offset != target.size()) {
            return core::Result<bool>::Failure(
                {core::ErrorCode::kIoFailure, "non-sequential write", "", false, false});
        }
        target.insert(target.end(), bytes.begin(), bytes.end());
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> Commit(const std::string&, const backup::BackupManifest& value) override {
        committed = staged;
        manifest = value;
        committed_ok = true;
        return core::Result<std::string>::Success("backup-1");
    }
    core::Result<bool> Abort(const std::string&) override {
        staged.clear();
        aborted = true;
        return core::Result<bool>::Success(true);
    }
    core::Result<backup::BackupManifest> LoadManifest(const std::string&) override {
        if (!committed_ok) {
            return core::Result<backup::BackupManifest>::Failure(
                {core::ErrorCode::kTargetNotFound, "missing archive", "", false, false});
        }
        return core::Result<backup::BackupManifest>::Success(manifest);
    }
    core::Result<Bytes> ReadChunk(const std::string&, const std::string& name,
                                 std::uint64_t offset, std::uint32_t length) override {
        if (!committed.count(name) || offset > committed[name].size() ||
            length > committed[name].size() - offset) {
            return core::Result<Bytes>::Failure(
                {core::ErrorCode::kIntegrityFailure, "missing archive bytes", "", false, false});
        }
        return core::Result<Bytes>::Success(Bytes(
            committed[name].begin() + static_cast<std::ptrdiff_t>(offset),
            committed[name].begin() + static_cast<std::ptrdiff_t>(offset + length)));
    }
};

class FakeApprovals final : public backup::IBackupApprovalGate {
public:
    bool accept{true};
    int calls{0};
    std::string hardware_id;
    std::uint64_t catalog_generation{0};
    std::vector<std::string> partitions;
    std::string destination;
    core::Result<bool> ConsumeCreateApproval(const std::string& reference,
        const std::string& hardware, std::uint64_t generation,
        const std::vector<std::string>& selected,
        const std::string& target) override {
        ++calls;
        hardware_id = hardware;
        catalog_generation = generation;
        partitions = selected;
        destination = target;
        return core::Result<bool>::Success(accept && reference == "approved-once");
    }
};

class FakeClock final : public backup::IBackupClock {
public:
    std::string NowUtc() const override { return "2026-12-29T08:00:00Z"; }
};

void Configure(FakePartitionSource& source) {
    source.snapshot.identity.hardware_id = "realme-rmx3085";
    source.snapshot.identity.verified = true;
    source.snapshot.catalog_generation = 42;
    source.snapshot.partitions = {
        {"boot", 17, "raw", false, false, "evidence-boot"},
    };
    source.data["boot"] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
}
}  // namespace

int main() {
    FakePartitionSource source;
    Configure(source);
    FakeArchive archive;
    FakeDigestProvider digests;
    FakeApprovals approvals;
    FakeClock clock;
    backup::StreamingBackupService service(source, archive, digests, approvals, clock);

    backup::BackupPlan plan{"destination-1", {"boot"}, false};
    auto created = service.Create(plan, "approved-once");
    assert(created.ok());
    assert(created.value() == "backup-1");
    assert(approvals.calls == 1);
    assert(approvals.hardware_id == "realme-rmx3085");
    assert(approvals.catalog_generation == 42);
    assert(approvals.partitions == std::vector<std::string>{"boot"});
    assert(approvals.destination == "destination-1");
    assert(archive.begin_calls == 1);
    assert(archive.committed_ok);
    assert(archive.committed["boot"] == source.data["boot"]);
    assert(archive.manifest.items.size() == 1);
    assert(archive.manifest.items[0].size_bytes == 17);

    auto inspected = service.Inspect("backup-1");
    assert(inspected.ok());
    assert(inspected.value().device_identity == "realme-rmx3085");
    auto verified = service.Verify("backup-1");
    assert(verified.ok() && verified.value());

    archive.committed["boot"][0] ^= 0xff;
    auto corrupted = service.Verify("backup-1");
    assert(!corrupted.ok());
    assert(corrupted.error().code == core::ErrorCode::kIntegrityFailure);

    auto restore = service.Restore("backup-1", {"boot"}, "approved-once");
    assert(!restore.ok());
    assert(restore.error().code == core::ErrorCode::kUnsupportedCapability);

    FakePartitionSource changing_source;
    Configure(changing_source);
    changing_source.change_generation_on_second_snapshot = true;
    FakeArchive changing_archive;
    FakeApprovals changing_approvals;
    backup::StreamingBackupService changing_service(
        changing_source, changing_archive, digests, changing_approvals, clock);
    auto stale = changing_service.Create(plan, "approved-once");
    assert(!stale.ok());
    assert(changing_archive.aborted);
    assert(!changing_archive.committed_ok);

    FakeApprovals rejecting_approvals;
    rejecting_approvals.accept = false;
    FakeArchive rejected_archive;
    backup::StreamingBackupService rejected_service(
        source, rejected_archive, digests, rejecting_approvals, clock);
    auto rejected = rejected_service.Create(plan, "wrong-reference");
    assert(!rejected.ok());
    assert(!rejected_archive.committed_ok);
    assert(rejected_archive.begin_calls == 0);
    assert(rejecting_approvals.calls == 1);
    return 0;
}
