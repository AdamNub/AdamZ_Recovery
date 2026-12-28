#include "adamz/device/android_counter_provisioning.h"

namespace adamz::device {
namespace {

core::Error Failure(const char* message) {
    return {core::ErrorCode::kSecurityViolation, message,
            "android-counter-provisioning", false, false};
}

bool Matches(const SecureCounterProvisioningRecord& record,
             const AndroidCounterQualificationPolicy& policy) {
    return record.provider_id == policy.expected_provider_id &&
           record.provider_version == policy.expected_provider_version &&
           record.security_domain == policy.expected_security_domain;
}

}  // namespace

AndroidSecureCounterProvisioning::AndroidSecureCounterProvisioning(
    const AndroidSecureCounterQualification& qualification,
    IAndroidSecureCounterProvisioningService& service)
    : qualification_(qualification), service_(service) {}

core::Result<SecureCounterProvisioningRecord>
AndroidSecureCounterProvisioning::InspectAndValidate(
    const AndroidCounterQualificationPolicy& policy) {
    auto inspected = service_.Inspect();
    if (!inspected.ok()) {
        return core::Result<SecureCounterProvisioningRecord>::Failure(
            inspected.error());
    }

    const auto& record = inspected.value();
    switch (record.state) {
        case SecureCounterProvisioningState::kUnprovisioned:
            if (record.counter != 0 || !record.provider_id.empty() ||
                !record.provider_version.empty() ||
                !record.security_domain.empty()) {
                return core::Result<SecureCounterProvisioningRecord>::Failure(
                    Failure("Unprovisioned service returned inconsistent state"));
            }
            return core::Result<SecureCounterProvisioningRecord>::Success(record);
        case SecureCounterProvisioningState::kProvisioned:
            if (!Matches(record, policy) || record.counter == 0) {
                return core::Result<SecureCounterProvisioningRecord>::Failure(
                    Failure("Provisioned counter binding or value mismatch"));
            }
            return core::Result<SecureCounterProvisioningRecord>::Success(record);
        case SecureCounterProvisioningState::kLocked:
            return core::Result<SecureCounterProvisioningRecord>::Failure(
                Failure("Secure counter provider is locked"));
        case SecureCounterProvisioningState::kCorrupt:
            return core::Result<SecureCounterProvisioningRecord>::Failure(
                Failure("Secure counter provisioning record is corrupt"));
        case SecureCounterProvisioningState::kUnsupported:
        default:
            return core::Result<SecureCounterProvisioningRecord>::Failure(
                Failure("Secure counter provisioning state is unsupported"));
    }
}

core::Result<SecureCounterProvisioningRecord>
AndroidSecureCounterProvisioning::EnsureProvisioned(
    const SignedAndroidCounterProviderEvidence& evidence,
    const AndroidCounterQualificationPolicy& policy) {
    auto qualified = qualification_.Verify(evidence, policy);
    if (!qualified.ok()) {
        return core::Result<SecureCounterProvisioningRecord>::Failure(
            qualified.error());
    }
    if (!qualified.value()) {
        return core::Result<SecureCounterProvisioningRecord>::Failure(
            Failure("Secure counter provider qualification failed"));
    }

    auto current = InspectAndValidate(policy);
    if (!current.ok()) {
        return current;
    }
    if (current.value().state == SecureCounterProvisioningState::kProvisioned) {
        // Idempotent recovery: never reset or reinitialize an existing counter.
        return current;
    }

    // A failed/ambiguous response is not treated as failure or success until
    // state is re-read. This recovers safely if the provider committed before
    // a transport interruption.
    auto provisioned = service_.ProvisionOnce(
        policy.expected_provider_id, policy.expected_provider_version,
        policy.expected_security_domain, 0, 1);
    (void)provisioned;

    auto after = InspectAndValidate(policy);
    if (!after.ok()) {
        return after;
    }
    if (after.value().state != SecureCounterProvisioningState::kProvisioned) {
        return core::Result<SecureCounterProvisioningRecord>::Failure(
            Failure("Secure counter remains unprovisioned after provisioning attempt"));
    }
    return after;
}

}  // namespace adamz::device
