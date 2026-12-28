#pragma once

#include <cstdint>
#include <string>

#include "adamz/device/android_counter_qualification.h"

namespace adamz::device {

enum class SecureCounterProvisioningState {
    kUnprovisioned,
    kProvisioned,
    kLocked,
    kCorrupt,
    kUnsupported,
};

struct SecureCounterProvisioningRecord {
    SecureCounterProvisioningState state{SecureCounterProvisioningState::kUnsupported};
    std::string provider_id;
    std::string provider_version;
    std::string security_domain;
    std::uint64_t counter{0};
};

// The implementation must store this record and counter atomically in the
// protected service. ProvisionOnce must be one-time, race-safe and non-resettable.
class IAndroidSecureCounterProvisioningService {
public:
    virtual ~IAndroidSecureCounterProvisioningService() = default;
    virtual core::Result<SecureCounterProvisioningRecord> Inspect() = 0;
    virtual core::Result<bool> ProvisionOnce(
        const std::string& provider_id,
        const std::string& provider_version,
        const std::string& security_domain,
        std::uint64_t expected_counter,
        std::uint64_t initial_counter) = 0;
};

class AndroidSecureCounterProvisioning final {
public:
    AndroidSecureCounterProvisioning(
        const AndroidSecureCounterQualification& qualification,
        IAndroidSecureCounterProvisioningService& service);

    // Call only after the central operation coordinator has authenticated an
    // explicit user-approved provisioning request. This class is not an auth gate.
    core::Result<SecureCounterProvisioningRecord> EnsureProvisioned(
        const SignedAndroidCounterProviderEvidence& evidence,
        const AndroidCounterQualificationPolicy& policy);

private:
    core::Result<SecureCounterProvisioningRecord> InspectAndValidate(
        const AndroidCounterQualificationPolicy& policy);

    const AndroidSecureCounterQualification& qualification_;
    IAndroidSecureCounterProvisioningService& service_;
};

}  // namespace adamz::device
