#pragma once

#include <algorithm>
#include <iterator>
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
    static bool IsKnownReadOnlyOperation(const std::string& operation) {
        static const char* const safe[] = {
            "inspect", "get_status", "list_files", "read_file", "download_log"
        };
        return std::any_of(std::begin(safe), std::end(safe),
            [&operation](const char* candidate) { return operation == candidate; });
    }

    static bool IsReadOnlyCapability(const std::string& capability) {
        return capability == "partition.metadata.read" ||
               capability == "device.inspect" ||
               capability == "storage.read" ||
               capability == "logs.read";
    }

    // Conservative baseline: unknown operations/capabilities are never
    // silently treated as read-only. Mutating or unknown requests require an
    // approval bound to the exact operation, target and parameter fingerprint.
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
        if (request.risk != RiskLevel::kReadOnly && request.risk != RiskLevel::kLow &&
            request.risk != RiskLevel::kHigh && request.risk != RiskLevel::kCritical) {
            return {Decision::kDeny, "Unknown risk classification is denied."};
        }
        const bool approval_required =
            request.risk == RiskLevel::kCritical ||
            request.risk == RiskLevel::kHigh ||
            !IsKnownReadOnlyOperation(request.operation_type) ||
            !IsReadOnlyCapability(request.capability);
        if (approval_required &&
            (!request.approval_present || !request.approval_scope_matches)) {
            return {Decision::kRequireApproval,
                    "A valid approval bound to this exact operation and target is required."};
        }
        return {Decision::kAllow, "Policy requirements satisfied."};
    }
};

}  // namespace adamz::security
