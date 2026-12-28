#include "adamz/device/compatibility_operation_gate.h"

#include <utility>

namespace adamz::device {

core::OperationReadiness DeviceCompatibilityOperationGate::Check(
    const core::OperationRequest& request) {
    // Operation type is caller supplied, so do not infer safety from risk alone.
    // Until an operation-to-capability policy is defined, only the explicit
    // non-mutating inspection operation is admitted by this adapter.
    if (request.risk != security::RiskLevel::kReadOnly ||
        request.operation_type != "inspect") {
        return {false, {}, {}, "Device compatibility gate currently permits inspection operations only."};
    }

    auto discovery = discovery_.Discover();
    if (!discovery.ok()) {
        return {false, {}, {}, "Fresh verified device discovery failed."};
    }

    auto assessment = assessor_.Assess(discovery.value());
    if (!assessment.ok() || !assessment.value().identity_verified ||
        assessment.value().hardware_id.empty() ||
        assessment.value().catalog_generation == 0) {
        return {false, {}, {}, "Fresh device compatibility assessment failed."};
    }

    for (const auto& capability : assessment.value().capabilities) {
        if (capability.capability_id != request.required_capability) continue;
        if (capability.readiness != CapabilityReadiness::kReadyReadOnly ||
            capability.evidence_reference.empty()) {
            return {false, assessment.value().hardware_id, {},
                    capability.reason.empty()
                        ? "Requested capability is not validated for read-only use."
                        : capability.reason};
        }
        return {true, assessment.value().hardware_id,
                capability.evidence_reference, capability.reason};
    }

    return {false, assessment.value().hardware_id, {},
            "Requested capability is absent from the fresh compatibility assessment."};
}

}  // namespace adamz::device
