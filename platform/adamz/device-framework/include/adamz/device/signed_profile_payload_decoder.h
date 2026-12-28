#pragma once

#include <cstdint>
#include <vector>

#include "adamz/device/device_identity_verifier.h"
#include "adamz/device/signed_profile_bundle.h"

namespace adamz::device {

// Canonical AZPF v1 binary payload decoder. Fields are encoded in the fixed
// order documented in docs/signed-device-profile-bundles.md.
class SignedDeviceProfilePayloadDecoder final {
public:
    core::Result<std::vector<DeviceIdentityProfileRule>> Decode(
        const VerifiedDeviceProfilePayload& payload) const;
};

class SignedProfileBoundDeviceIdentityVerifier final
    : public IVerifiedDeviceIdentitySource {
public:
    SignedProfileBoundDeviceIdentityVerifier(
        IDeviceTreeIdentitySource& device_tree,
        IAndroidBootIdentitySource& boot,
        const VerifiedDeviceProfilePayload& authenticated_payload);

    core::Result<recovery::DeviceIdentity> QueryVerifiedIdentity() override;

private:
    IDeviceTreeIdentitySource& device_tree_;
    IAndroidBootIdentitySource& boot_;
    core::Result<std::vector<DeviceIdentityProfileRule>> decoded_profiles_;
};

}  // namespace adamz::device
