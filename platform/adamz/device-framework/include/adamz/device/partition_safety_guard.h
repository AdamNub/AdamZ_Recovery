#pragma once

#include <cstdint>
#include <string>

#include "adamz/device/partition_mapping.h"
#include "adamz/security/authorization.h"

namespace adamz::device {

enum class PartitionOperation {
    kFlash,
    kWipe,
    kFormat,
    kRestore,
};

struct PartitionSafetyRequest {
    std::string caller_id;
    PartitionOperation operation{PartitionOperation::kFlash};
    std::string logical_name;
    std::string parameters_fingerprint;
    std::string approval_reference;
    std::uint64_t requested_bytes{0};
    std::uint64_t now_unix_seconds{0};
};

struct PartitionSafetyPermit {
    std::string logical_name;
    std::string opaque_target_reference;
    std::uint64_t verified_partition_size{0};
    std::uint64_t catalog_generation{0};
    std::string mapping_evidence_reference;
};

// Final pre-operation gate. A successful call consumes the exact, one-time
// approval. It does not perform I/O or itself execute an operation.
class PartitionSafetyGuard {
public:
    core::Result<PartitionSafetyPermit> Authorize(
        const PartitionCatalogSnapshot& catalog,
        const recovery::DeviceIdentity& freshly_querified_identity,
        const VerifiedPartitionMapping& mapping,
        const PartitionSafetyRequest& request,
        security::AuthorizationRegistry& authorizations) const;
};

}  // namespace adamz::device
