#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/device/device_identity_verifier.h"
#include "adamz/device/profiled_boot_control_source.h"
#include "adamz/device/signed_profile_bundle.h"

namespace adamz::device {

// Authenticated AZPF v2 descriptor for the fixed AOSP bootloader_control region.
struct BootControlRegionProfile {
    std::string hardware_id;
    std::string profile_reference;
    std::string source_partition;
    std::uint64_t byte_offset{0};
    std::uint32_t byte_length{0};
    std::string evidence_reference;
};

// AZPF v1 carries identity rules. AZPF v2 additionally carries an
// authenticated, exact AOSP boot_control v1 region for each profile.
class SignedDeviceProfilePayloadDecoder final {
public:
    core::Result<std::vector<DeviceIdentityProfileRule>> Decode(
        const VerifiedDeviceProfilePayload& payload) const;
    core::Result<std::vector<BootControlRegionProfile>> DecodeBootControlRegions(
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
