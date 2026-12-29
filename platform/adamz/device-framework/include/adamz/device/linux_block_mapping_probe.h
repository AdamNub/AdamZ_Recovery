#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "adamz/device/current_catalog_block_device_resolver.h"

namespace adamz::device {

struct BlockDeviceNodeIdentity {
    bool is_block_device{false};
    std::uint32_t major{0};
    std::uint32_t minor{0};
};

class IBlockDeviceNodeInspector {
public:
    virtual ~IBlockDeviceNodeInspector() = default;
    virtual core::Result<BlockDeviceNodeIdentity> Inspect(
        const std::string& canonical_node_path) = 0;
};

// Uses stat(2) only: it follows /dev/block symlinks but never opens a device.
class PosixBlockDeviceNodeInspector final : public IBlockDeviceNodeInspector {
public:
    core::Result<BlockDeviceNodeIdentity> Inspect(
        const std::string& canonical_node_path) override;
};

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

    explicit PosixLinuxBlockMappingProbe(
        std::string root = "/sys/block",
        std::string device_node_root = "/dev/block",
        IBlockDeviceNodeInspector* node_inspector = nullptr)
        : root_(std::move(root)),
          device_node_root_(std::move(device_node_root)),
          node_inspector_(node_inspector) {}

    core::Result<std::vector<PartitionMappingEvidence>> ReadMappings(
        const PartitionCatalogSnapshot& catalog) override;
    core::Result<VerifiedBlockDeviceTarget> ResolveVerifiedMapping(
        const VerifiedPartitionMapping& mapping) override;

private:
    core::Result<std::vector<Record>> Scan() const;

    std::string root_;
    std::string device_node_root_;
    IBlockDeviceNodeInspector* node_inspector_;
    std::mutex mutex_;
    std::vector<Record> last_;
    std::uint64_t generation_{0};
};

}  // namespace adamz::device
