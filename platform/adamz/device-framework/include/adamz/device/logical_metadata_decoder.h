#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "adamz/device/logical_metadata.h"
namespace adamz::device {
class ISha256Provider {
public:
 virtual ~ISha256Provider() = default;
 virtual bool Digest(const std::uint8_t* data, std::size_t size,
                     std::array<std::uint8_t, 32>* output) const = 0;
};
class LogicalMetadataDecoder {
public:
 core::Result<LogicalMetadataModel> Decode(
     const std::vector<std::uint8_t>& super_image, const std::string& hardware_id,
     std::uint64_t catalog_generation, std::uint32_t metadata_slot,
     const std::string& source_evidence_reference, const ISha256Provider& sha256) const;
};
}  // namespace adamz::device
