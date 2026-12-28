#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/device/signed_profile_bundle.h"

namespace adamz::device {

enum AndroidCounterGuarantee : std::uint32_t {
    kCounterSurvivesReboot = 1u << 0,
    kCounterSurvivesRecoveryReflash = 1u << 1,
    kCounterAtomicCompareAndAdvance = 1u << 2,
    kCounterAccessControlled = 1u << 3,
};

constexpr std::uint32_t kRequiredAndroidCounterGuarantees =
    kCounterSurvivesReboot |
    kCounterSurvivesRecoveryReflash |
    kCounterAtomicCompareAndAdvance |
    kCounterAccessControlled;

struct SignedAndroidCounterProviderEvidence {
    std::string signing_key_id;
    std::string provider_id;
    std::string provider_version;
    std::string security_domain;
    std::uint32_t guarantees{0};
    std::vector<std::uint8_t> signature;
};

struct AndroidCounterQualificationPolicy {
    std::vector<std::uint8_t> trusted_public_key;
    std::string trusted_key_id;
    std::string expected_provider_id;
    std::string expected_provider_version;
    std::string expected_security_domain;
    std::uint32_t required_guarantees{kRequiredAndroidCounterGuarantees};
};

class AndroidSecureCounterQualification final {
public:
    explicit AndroidSecureCounterQualification(
        const IEd25519SignatureVerifier& signature_verifier);

    core::Result<bool> Verify(
        const SignedAndroidCounterProviderEvidence& evidence,
        const AndroidCounterQualificationPolicy& policy) const;

    static std::vector<std::uint8_t> CanonicalMessage(
        const SignedAndroidCounterProviderEvidence& evidence);

private:
    const IEd25519SignatureVerifier& signature_verifier_;
};

}  // namespace adamz::device
