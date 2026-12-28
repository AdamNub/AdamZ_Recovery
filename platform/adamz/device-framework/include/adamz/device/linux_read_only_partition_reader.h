#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "adamz/device/profiled_boot_control_source.h"
namespace adamz::device {
struct VerifiedBlockDeviceTarget {
    std::string canonical_device_node;
    std::uint32_t expected_major{0};
    std::uint32_t expected_minor{0};
    std::uint64_t expected_size_bytes{0};
};
class IVerifiedBlockDeviceResolver {
public:
    virtual ~IVerifiedBlockDeviceResolver() = default;
    virtual core::Result<VerifiedBlockDeviceTarget> Resolve(const std::string& opaque_target_reference) = 0;
};
class PosixReadOnlyPartitionRegionReader final : public IReadOnlyPartitionRegionReader {
public:
    explicit PosixReadOnlyPartitionRegionReader(IVerifiedBlockDeviceResolver& resolver) : resolver_(resolver) {}
    core::Result<std::vector<std::uint8_t>> Read(const std::string& opaque_target_reference,
        std::uint64_t byte_offset, std::uint32_t byte_length) override;
private:
    IVerifiedBlockDeviceResolver& resolver_;
};
}  // namespace adamz::device
