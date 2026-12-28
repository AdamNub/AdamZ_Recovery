#pragma once

#include <algorithm>
#include <string>
#include <vector>

namespace adamz::security {

enum class Decision { kAllow, kRequireApproval, kDeny };
enum class RiskLevel { kReadOnly, kLow, kHigh, kCritical };

struct PolicyRequest {
    std::string caller_id;
    std::string capability;
    std::string operation_type;
    std::string target;
    std::string parameters_fingerprint;
    RiskLevel risk{RiskLevel::kCritical};
    bool device_identity_verified{false};
    bool preflight_passed{false};
    bool approval_present{false};
    bool approval_scope_matches{false};
};

struct PolicyResult {
    Decision decision{Decision::kDeny};
    std::string reason;
};

class PolicyEngine {
public:
    // Conservative baseline: unknown callers/capabilities and missing evidence
    // are denied. High-risk operations require a scoped approval.
    PolicyResult Evaluate(const PolicyRequest& request) const {
        if (request.caller_id.empty() || request.capability.empty() ||
            request.operation_type.empty() || request.target.empty()) {
            return {Decision::kDeny, "Required request identity or scope is missing."};
        }
        if (!request.device_identity_verified) {
            return {Decision::kDeny, "Device identity has not been verified."};
        }
        if (!request.preflight_passed) {
            return {Decision::kDeny, "Operation preflight has not passed."};
        }
        if (request.risk != RiskLevel::kReadOnly && request.risk != RiskLevel::kLow &&\n            request.risk != RiskLevel::kHigh && request.risk != RiskLevel::kCritical) {\n            return {Decision::kDeny, "Unknown risk classification is denied."};\n        }\n        // Caller-supplied risk labels are not authoritative: every operation\n        // outside the narrow read-only allowlist requires scoped approval.\n        const bool approval_required =\n            request.risk == RiskLevel::kCritical || request.risk == RiskLevel::kHigh ||\n            !IsKnownReadOnlyOperation(request.operation_type) ||\n            !IsReadOnlyCapability(request.capability);\n        if (approval_required) {
            if (!request.approval_present || !request.approval_scope_matches) {
                return {Decision::kRequireApproval,
                        "A valid approval bound to this exact operation and target is required."};
            }
        }
        return {Decision::kAllow, "Policy requirements satisfied."};
    }
};

}  // namespace adamz::security
