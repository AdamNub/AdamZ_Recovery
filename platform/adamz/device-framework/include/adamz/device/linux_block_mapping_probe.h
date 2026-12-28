#pragma once
#include <mutex>
#include <string>
#include <vector>
#include "adamz/device/current_catalog_block_device_resolver.h"
namespace adamz::device {
class PosixLinuxBlockMappingProbe final : public IPartitionMappingEvidenceSource, public IVerifiedBlockDeviceNodeSource {
public:
 explicit PosixLinuxBlockMappingProbe(std::string root="/sys/block"):root_(std::move(root)){}
 core::Result<std::vector<PartitionMappingEvidence>> ReadMappings(const PartitionCatalogSnapshot&) override;
 core::Result<VerifiedBlockDeviceTarget> ResolveVerifiedMapping(const VerifiedPartitionMapping&) override;
private:
 struct Record {std::string logical,node;std::uint32_t major,minor;std::uint64_t bytes;};
 core::Result<std::vector<Record>> Scan() const;
 std::string root_;std::mutex mutex_;std::vector<Record> last_;std::uint64_t generation_{0};
};
}
