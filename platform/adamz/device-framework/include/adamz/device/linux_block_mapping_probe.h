#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "adamz/device/current_catalog_block_device_resolver.h"

namespace adamz::device {

class PosixLinuxBlockMappingProbe final
    : public IPartitionMappingEvidenceSource,
      public IVerifiedBlockDeviceNodeSource {
public:
    struct Record {
        std::string logical;
        std::string node;
        std::uint32_t major{0};
        std::uint32_t minor{0};
        std::uint64_t bytes{0};
    };

    explicit PosixLinuxBlockMappingProbe(std::string root = "/sys/block")
        : root_(std::move(root)) {}

    core::Result<std::vector<PartitionMappingEvidence>> ReadMappings(
        const PartitionCatalogSnapshot& catalog) override;
    core::Result<VerifiedBlockDeviceTarget> ResolveVerifiedMapping(
        const VerifiedPartitionMapping& mapping) override;

private:
    core::Result<std::vector<Record>> Scan() const;

    std::string root_;
    std::mutex mutex_;
    std::vector<Record> last_;
    std::uint64_t generation_{0};
};

}  // namespace adamz::device
