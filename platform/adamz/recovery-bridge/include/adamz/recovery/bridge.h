#pragma once

#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::recovery {

struct DeviceIdentity {
    std::string manufacturer;
    std::string product;
    std::string codename;
    std::string hardware_id;
    bool verified{false};
};

struct PartitionInfo {
    std::string logical_name;
    std::uint64_t size_bytes{0};
    std::string filesystem;
    bool mountable{false};
    bool writable{false};
    std::string evidence_reference;
};

struct PreflightEvidence {
    bool passed{false};
    std::string device_identity_reference;
    std::string target_reference;
    std::string capability_reference;
    std::vector<std::string> warnings;
    std::vector<std::string> blockers;
};

struct OperationProgress {
    core::OperationId operation_id;
    std::uint64_t completed{0};
    std::uint64_t total{0};
    std::string phase;
};

struct BridgeResult {
    bool accepted{false};
    core::OperationId operation_id;
    std::string diagnostic_reference;
};

// Contract only: concrete implementations are supplied by the pinned recovery
// foundation and a separately validated device adapter. No raw block path is
// exposed to UI, plugins, or optional services.
class IRecoveryBridge {
public:
    virtual ~IRecoveryBridge() = default;
    virtual core::Result<DeviceIdentity> QueryIdentity() = 0;
    virtual core::Result<std::vector<PartitionInfo>> QueryPartitions() = 0;
    virtual core::Result<PreflightEvidence> Preflight(
        const std::string& operation_type,
        const std::string& logical_target) = 0;
    virtual core::Result<BridgeResult> SubmitApprovedOperation(
        const std::string& operation_type,
        const std::string& logical_target,
        const std::string& parameters_fingerprint,
        const std::string& authorization_reference) = 0;
    virtual core::Result<OperationProgress> QueryProgress(
        const core::OperationId& operation_id) = 0;
};

}  // namespace adamz::recovery
