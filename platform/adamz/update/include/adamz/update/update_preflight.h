#pragma once

#include <cstdint>
#include <string>

#include "adamz/core/types.h"
#include "adamz/update/update.h"

namespace adamz::update {

struct UpdateDeviceSnapshot {
    bool identity_verified{false};
    std::string hardware_id;
    std::uint64_t catalog_generation{0};
    std::string installed_version;
};

struct UpdateSignatureEvidence {
    bool valid{false};
    std::string signed_digest;
    std::string signer_key_id;
    std::string evidence_reference;
};

class IUpdateSignatureVerifier {
public:
    virtual ~IUpdateSignatureVerifier() = default;
    virtual core::Result<UpdateSignatureEvidence> Verify(
        const UpdateCandidate& candidate) = 0;
};

struct UpdatePreflightResult {
    std::string hardware_id;
    std::uint64_t catalog_generation{0};
    std::string current_version;
    std::string offered_version;
    std::string package_reference;
    std::string digest;
    std::string signer_key_id;
    std::string signature_evidence_reference;
    bool rollback_check_passed{false};
    bool user_approval_required{true};
    bool installation_permitted{false};
};

// Validates one already-discovered candidate. It does not contact a server,
// download or hash package bytes, consume approval, or install an update.
class UpdatePreflightValidator final {
public:
    explicit UpdatePreflightValidator(IUpdateSignatureVerifier& verifier)
        : verifier_(verifier) {}

    core::Result<UpdatePreflightResult> Validate(
        const UpdateDeviceSnapshot& device,
        const UpdateCandidate& candidate);

private:
    IUpdateSignatureVerifier& verifier_;
};

}  // namespace adamz::update
