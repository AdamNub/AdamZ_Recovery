#include <cassert>
#include <cstdint>
#include <vector>

#include "adamz/device/android_counter_provisioning.h"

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

class FakeProvisioningService final : public IAndroidSecureCounterProvisioningService {
public:
    adamz::core::Result<SecureCounterProvisioningRecord> Inspect() override {
        if (inspect_error) return adamz::core::Result<SecureCounterProvisioningRecord>::Failure(
            {adamz::core::ErrorCode::kIoFailure, "inspect failed", "fake", false, false});
        return adamz::core::Result<SecureCounterProvisioningRecord>::Success(record);
    }

    adamz::core::Result<bool> ProvisionOnce(const std::string& id,
        const std::string& version, const std::string& domain,
        std::uint64_t expected, std::uint64_t initial) override {
        ++calls;
        if (record.state != SecureCounterProvisioningState::kUnprovisioned ||
            record.counter != expected || initial <= expected) {
            return adamz::core::Result<bool>::Success(false);
        }
        record.state = SecureCounterProvisioningState::kProvisioned;
        record.provider_id = id;
        record.provider_version = version;
        record.security_domain = domain;
        record.counter = initial;
        if (lose_reply) return adamz::core::Result<bool>::Failure(
            {adamz::core::ErrorCode::kIoFailure, "reply lost after commit", "fake", false, false});
        return adamz::core::Result<bool>::Success(true);
    }

    SecureCounterProvisioningRecord record{
        SecureCounterProvisioningState::kUnprovisioned, "", "", "", 0};
    int calls{0};
    bool inspect_error{false};
    bool lose_reply{false};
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

    SignedAndroidCounterProviderEvidence evidence;
    evidence.signing_key_id = policy.trusted_key_id;
    evidence.provider_id = policy.expected_provider_id;
    evidence.provider_version = policy.expected_provider_version;
    evidence.security_domain = policy.expected_security_domain;
    evidence.guarantees = kRequiredAndroidCounterGuarantees;
    evidence.signature = crypto.expected_signature;
    crypto.expected_message = AndroidSecureCounterQualification::CanonicalMessage(evidence);

    FakeProvisioningService service;
    AndroidSecureCounterProvisioning manager(qualification, service);
    auto first = manager.EnsureProvisioned(evidence, policy);
    assert(first.ok() && first.value().counter == 1);
    assert(service.calls == 1);

    auto repeated = manager.EnsureProvisioned(evidence, policy);
    assert(repeated.ok() && repeated.value().counter == 1);
    assert(service.calls == 1);  // no reset/reprovision

    FakeProvisioningService interrupted;
    interrupted.lose_reply = true;
    AndroidSecureCounterProvisioning interrupted_manager(qualification, interrupted);
    auto recovered = interrupted_manager.EnsureProvisioned(evidence, policy);
    assert(recovered.ok() && recovered.value().counter == 1);
    assert(interrupted.calls == 1);

    FakeProvisioningService wrong_binding;
    wrong_binding.record = {SecureCounterProvisioningState::kProvisioned,
        "other.provider", "2.2", "tee.rollback", 4};
    AndroidSecureCounterProvisioning wrong_manager(qualification, wrong_binding);
    assert(!wrong_manager.EnsureProvisioned(evidence, policy).ok());
    assert(wrong_binding.calls == 0);

    FakeProvisioningService corrupt;
    corrupt.record = {SecureCounterProvisioningState::kUnprovisioned,
        "", "", "", 9};
    AndroidSecureCounterProvisioning corrupt_manager(qualification, corrupt);
    assert(!corrupt_manager.EnsureProvisioned(evidence, policy).ok());
    assert(corrupt.calls == 0);

    FakeProvisioningService bad_signature;
    evidence.signature[0] ^= 1;
    AndroidSecureCounterProvisioning bad_manager(qualification, bad_signature);
    assert(!bad_manager.EnsureProvisioned(evidence, policy).ok());
    assert(bad_signature.calls == 0);
    return 0;
}
