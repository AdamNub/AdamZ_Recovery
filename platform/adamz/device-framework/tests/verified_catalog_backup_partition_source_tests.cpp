#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string>
#include <stdexcept>
#include <vector>

#include "adamz/device/verified_catalog_backup_partition_source.h"

namespace {
using namespace adamz;

class FakeMappings final : public device::IPartitionMappingEvidenceSource {
public:
    bool stale{false};
    bool throw_on_read{false};
    core::Result<std::vector<device::PartitionMappingEvidence>> ReadMappings(
        const device::PartitionCatalogSnapshot& snapshot) override {
        if (throw_on_read) throw std::runtime_error("fixture mapping exception");
        const auto generation = stale ? snapshot.generation - 1 : snapshot.generation;
        return core::Result<std::vector<device::PartitionMappingEvidence>>::Success({
            {"boot", snapshot.identity.hardware_id, "opaque-boot", 9000,
             generation, "mapping-evidence-1"},
        });
    }
};

class FakeRegionReader final : public device::IReadOnlyPartitionRegionReader {
public:
    std::vector<std::uint8_t> bytes;
    std::uint32_t largest_read{0};
    bool throw_on_read{false};
    bool block_next_read{false};
    bool read_started{false};
    bool allow_read{false};
    std::mutex mutex;
    std::condition_variable condition;
    core::Result<std::vector<std::uint8_t>> Read(
        const std::string& target, std::uint64_t offset, std::uint32_t length) override {
        if (throw_on_read) throw std::runtime_error("fixture region reader exception");
        {
            std::unique_lock<std::mutex> lock(mutex);
            if (block_next_read) {
                block_next_read = false;
                read_started = true;
                condition.notify_all();
                condition.wait(lock, [&] { return allow_read; });
            }
        }
        largest_read = std::max(largest_read, length);
        if (target != "opaque-boot" || offset > bytes.size() ||
            length > bytes.size() - offset) {
            return core::Result<std::vector<std::uint8_t>>::Failure(
                {core::ErrorCode::kIoFailure, "bad test read", "", false, false});
        }
        return core::Result<std::vector<std::uint8_t>>::Success(
            std::vector<std::uint8_t>(
                bytes.begin() + static_cast<std::ptrdiff_t>(offset),
                bytes.begin() + static_cast<std::ptrdiff_t>(offset + length)));
    }
};

recovery::DeviceIdentity Identity() {
    return {"realme", "RMX3085", "nashc", "realme-rmx3085", true};
}

std::vector<recovery::PartitionInfo> Partitions() {
    return {{"boot", 9000, "raw", false, false, "partition-evidence"}};
}
}  // namespace

int main() {
    device::PartitionCatalog catalog;
    assert(catalog.Replace(Identity(), Partitions(), "snapshot-evidence").ok());

    FakeMappings mappings;
    FakeRegionReader reader;
    for (std::uint32_t i = 0; i < 9000; ++i) {
        reader.bytes.push_back(static_cast<std::uint8_t>(i % 251));
    }

    backup::PartitionReadOperationGate operation_gate;
    device::VerifiedCatalogBackupPartitionSource source(catalog, mappings, reader, operation_gate);
    auto snapshot = source.Snapshot();
    assert(snapshot.ok());
    assert(snapshot.value().identity.hardware_id == "realme-rmx3085");
    assert(snapshot.value().catalog_generation == 1);
    assert(snapshot.value().partitions.size() == 1);

    auto bytes = source.Read("boot", 1, 100, 8500);
    assert(bytes.ok());
    assert(bytes.value().size() == 8500);
    assert(reader.largest_read <= 4096);
    assert(bytes.value().front() == reader.bytes[100]);
    assert(bytes.value().back() == reader.bytes[8599]);

    assert(source.CloseAndDrainReads(std::chrono::milliseconds(10)));
    assert(!source.Snapshot().ok());
    assert(!source.Read("boot", 1, 0, 10).ok());
    assert(source.ResumeReads());

    reader.block_next_read = true;
    reader.read_started = false;
    reader.allow_read = false;
    core::Result<std::vector<std::uint8_t>> concurrent_read =
        core::Result<std::vector<std::uint8_t>>::Failure(
            {core::ErrorCode::kInternalError, "read not started", {}, false, false});
    std::thread active_reader([&] {
        concurrent_read = source.Read("boot", 1, 0, 10);
    });
    {
        std::unique_lock<std::mutex> lock(reader.mutex);
        reader.condition.wait(lock, [&] { return reader.read_started; });
    }
    assert(!source.CloseAndDrainReads(std::chrono::milliseconds(5)));
    assert(!source.Snapshot().ok());
    {
        std::lock_guard<std::mutex> lock(reader.mutex);
        reader.allow_read = true;
    }
    reader.condition.notify_all();
    active_reader.join();
    assert(concurrent_read.ok());
    assert(source.CloseAndDrainReads(std::chrono::milliseconds(10)));
    assert(source.ResumeReads());

    auto stale = source.Read("boot", 99, 0, 10);
    assert(!stale.ok());

    mappings.throw_on_read = true;
    auto mapping_exception = source.Snapshot();
    assert(!mapping_exception.ok() &&
           mapping_exception.error().code == core::ErrorCode::kInternalError);
    mappings.throw_on_read = false;
    reader.throw_on_read = true;
    auto reader_exception = source.Read("boot", 1, 0, 10);
    assert(!reader_exception.ok() &&
           reader_exception.error().code == core::ErrorCode::kInternalError);
    reader.throw_on_read = false;

    mappings.stale = true;
    auto stale_mapping = source.Snapshot();
    assert(!stale_mapping.ok());
    mappings.stale = false;

    assert(catalog.Replace(Identity(), Partitions(), "snapshot-evidence-2").ok());
    auto old_generation = source.Read("boot", 1, 0, 10);
    assert(!old_generation.ok());
    auto fresh = source.Snapshot();
    assert(fresh.ok());
    assert(fresh.value().catalog_generation == 2);
    return 0;
}
