#include <cassert>
#include <cstdint>
#include <vector>

#include "adamz/device/android_counter_qualification.h"

namespace {
using namespace adamz::device;

class FakeVerifier final : public IEd25519SignatureVerifier {
public:
    bool Verify(const std::vector<std::uint8_t>& key,
                const std::vector<std::uint8_t>& message,
                const std::vector<std::uint8_t>& signature) const override {
        return key == expected_key && message == expected_message &&
               signature == expected_signature;
    }
    std::vector<std::uint8_t> expected_key = std::vector<std::uint8_t>(32, 0x31);
    std::vector<std::uint8_t> expected_message;
    std::vector<std::uint8_t> expected_signature = std::vector<std::uint8_t>(64, 0x42);
};
}  // namespace

int main() {
    FakeVerifier crypto;
    AndroidSecureCounterQualification qualification(crypto);
    AndroidCounterQualificationPolicy policy;
    policy.trusted_public_key = crypto.expected_key;
    policy.trusted_key_id = "platform-root-1";
    policy.expected_provider_id = "vendor.secure-counter";
    policy.expected_provider_version = "2.2";
    policy.expected_security_domain = "tee.rollback";
    policy.required_guarantees = kRequiredAndroidCounterGuarantees;

    SignedAndroidCounterProviderEvidence evidence;
    evidence.signing_key_id = policy.trusted_key_id;
    evidence.provider_id = policy.expected_provider_id;
    evidence.provider_version = "2.2";
    evidence.security_domain = policy.expected_security_domain;
    evidence.guarantees = kRequiredAndroidCounterGuarantees;
    evidence.signature = crypto.expected_signature;
    crypto.expected_message = AndroidSecureCounterQualification::CanonicalMessage(evidence);

    auto valid = qualification.Verify(evidence, policy);
    assert(valid.ok() && valid.value());

    evidence.guarantees &= ~kCounterSurvivesRecoveryReflash;
    assert(qualification.Verify(evidence, policy).ok());
    assert(!qualification.Verify(evidence, policy).value());

    evidence.guarantees = kRequiredAndroidCounterGuarantees;
    evidence.provider_id = "untrusted.provider";
    assert(!qualification.Verify(evidence, policy).value());

    evidence.provider_id = policy.expected_provider_id;
    evidence.signature[0] ^= 1;
    assert(!qualification.Verify(evidence, policy).value());

    evidence.signature = crypto.expected_signature;
    evidence.security_domain = "ordinary.file";
    assert(!qualification.Verify(evidence, policy).value());

    policy.trusted_public_key.clear();
    assert(!qualification.Verify(evidence, policy).ok());
    return 0;
}
