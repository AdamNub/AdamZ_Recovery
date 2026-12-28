#pragma once

#include <string>
#include <utility>
#include <vector>

#include "adamz/device/device_tree_identity.h"
#include "adamz/device/linux_partition_provider.h"

namespace adamz::device {

struct AndroidBootIdentityEvidence {
    std::string manufacturer;
    std::string product;
    std::string device;
    std::string hardware;
    std::string evidence_reference;
};

class IAndroidBootIdentitySource {
public:
    virtual ~IAndroidBootIdentitySource() = default;
    virtual core::Result<AndroidBootIdentityEvidence> ReadBootIdentityEvidence() = 0;
};

// This is a reviewed mapping rule, not runtime evidence. Production rules must
// be packaged from a trusted, authenticated profile database.
struct DeviceIdentityProfileRule {
    std::string device_tree_compatible;
    std::string expected_model;
    std::string boot_manufacturer;
    std::string boot_product;
    std::string boot_device;
    std::string boot_hardware;
    std::string manufacturer;
    std::string product;
    std::string codename;
    std::string hardware_id;
    std::string profile_reference;
};

class ProfileBoundDeviceIdentityVerifier final : public IVerifiedDeviceIdentitySource {
public:
    ProfileBoundDeviceIdentityVerifier(
        IDeviceTreeIdentitySource& device_tree,
        IAndroidBootIdentitySource& boot,
        std::vector<DeviceIdentityProfileRule> reviewed_rules)
        : device_tree_(device_tree), boot_(boot), rules_(std::move(reviewed_rules)) {}

    core::Result<recovery::DeviceIdentity> QueryVerifiedIdentity() override;

private:
    IDeviceTreeIdentitySource& device_tree_;
    IAndroidBootIdentitySource& boot_;
    std::vector<DeviceIdentityProfileRule> rules_;
};

}  // namespace adamz::device
