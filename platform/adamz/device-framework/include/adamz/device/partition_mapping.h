#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/device/partition_catalog.h"

namespace adamz::device {

// Opaque target references are issued by a trusted platform probe. They are
// identifiers, never filesystem paths supplied by UI or plugins.
struct PartitionMappingEvidence {
    std::string logical_name;
    std::string hardware_id;
    std::string opaque_target_reference;
    std::uint64_t size_bytes{0};
    std::uint64_t catalog_generation{0};
    std::string probe_evidence_reference;
};

struct VerifiedPartitionMapping {
    std::string logical_name;
    std::string opaque_target_reference;
    std::uint64_t size_bytes{0};
    std::uint64_t catalog_generation{0};
    std::string verification_evidence_reference;
};

class PartitionMappingVerifier {
public:
    core::Result<std::vector<VerifiedPartitionMapping>> Verify(
        const PartitionCatalogSnapshot& catalog,
        const std::vector<PartitionMappingEvidence>& evidence) const;
};

}  // namespace adamz::device
