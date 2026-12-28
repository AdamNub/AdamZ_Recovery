#include "adamz/update/update_preflight.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <limits>
#include <vector>
#include <utility>

namespace adamz::update {
namespace {

core::Error Denied(core::ErrorCode code, const std::string& message) {
    return {code, message, "update-preflight", false, false};
}

bool IsDigest(const std::string& value) {
    return value.size() == 64 &&
        std::all_of(value.begin(), value.end(), [](unsigned char c) {
            return std::isxdigit(c) != 0;
        });
}

// Deliberately accepts only three-component numeric versions. Ambiguous
// prerelease/build metadata is rejected until channel semantics are specified.
bool ParseVersion(const std::string& value, std::vector<std::uint32_t>* parts) {
    if (value.empty() || value.size() > 32) return false;
    parts->clear();
    std::size_t start = 0;
    while (start < value.size()) {
        const auto end = value.find('.', start);
        const auto length = (end == std::string::npos ? value.size() : end) - start;
        if (length == 0 || length > 10 ||
            (length > 1 && value[start] == '0')) return false;
        std::uint64_t number = 0;
        for (std::size_t i = start; i < start + length; ++i) {
            const unsigned char c = static_cast<unsigned char>(value[i]);
            if (!std::isdigit(c)) return false;
            number = number * 10 + static_cast<unsigned>(c - '0');
            if (number > std::numeric_limits<std::uint32_t>::max()) return false;
        }
        parts->push_back(static_cast<std::uint32_t>(number));
        if (end == std::string::npos) break;
        if (end + 1 == value.size()) return false;
        start = end + 1;
    }
    return parts->size() == 3;
}

bool IsNewer(const std::vector<std::uint32_t>& offered,
             const std::vector<std::uint32_t>& current) {
    for (std::size_t i = 0; i < 3; ++i) {
        if (offered[i] != current[i]) return offered[i] > current[i];
    }
    return false;
}

}  // namespace

core::Result<UpdatePreflightResult> UpdatePreflightValidator::Validate(
    const UpdateDeviceSnapshot& device,
    const UpdateCandidate& candidate) {
    if (!device.identity_verified || device.hardware_id.empty() ||
        device.catalog_generation == 0) {
        return core::Result<UpdatePreflightResult>::Failure(
            Denied(core::ErrorCode::kPreconditionFailed,
                   "A verified device identity and current catalog generation are required"));
    }
    if (candidate.package_reference.empty() || candidate.package_reference.size() > 512 ||
        candidate.target_device_family != device.hardware_id ||
        candidate.signing_key_id.empty() || !IsDigest(candidate.digest)) {
        return core::Result<UpdatePreflightResult>::Failure(
            Denied(core::ErrorCode::kInvalidArgument,
                   "Update candidate reference, hardware family, signer or digest is invalid"));
    }

    std::vector<std::uint32_t> current;
    std::vector<std::uint32_t> offered;
    if (!ParseVersion(device.installed_version, &current) ||
        !ParseVersion(candidate.version, &offered) ||
        !IsNewer(offered, current)) {
        return core::Result<UpdatePreflightResult>::Failure(
            Denied(core::ErrorCode::kPolicyDenied,
                   "Update version is malformed or does not advance the installed version"));
    }

    auto evidence = verifier_.Verify(candidate);
    if (!evidence.ok() || !evidence.value().valid ||
        evidence.value().signed_digest != candidate.digest ||
        evidence.value().signer_key_id != candidate.signing_key_id ||
        evidence.value().evidence_reference.empty()) {
        return core::Result<UpdatePreflightResult>::Failure(
            Denied(core::ErrorCode::kSignatureInvalid,
                   "Update signature verification failed or evidence does not match candidate"));
    }

    UpdatePreflightResult result;
    result.hardware_id = device.hardware_id;
    result.catalog_generation = device.catalog_generation;
    result.current_version = device.installed_version;
    result.offered_version = candidate.version;
    result.package_reference = candidate.package_reference;
    result.digest = candidate.digest;
    result.signer_key_id = evidence.value().signer_key_id;
    result.signature_evidence_reference = evidence.value().evidence_reference;
    result.rollback_check_passed = true;
    result.user_approval_required = true;
    result.installation_permitted = false;
    return core::Result<UpdatePreflightResult>::Success(std::move(result));
}

}  // namespace adamz::update
