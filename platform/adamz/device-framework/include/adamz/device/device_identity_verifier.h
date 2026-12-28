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

class IAndroidSystemPropertyReader {
public:
    virtual ~IAndroidSystemPropertyReader() = default;
    virtual core::Result<std::string> ReadProperty(const std::string& name) = 0;
};

class IAndroidBootIdentitySource {
public:
    virtual ~IAndroidBootIdentitySource() = default;
    virtual core::Result<AndroidBootIdentityEvidence> ReadBootIdentityEvidence() = 0;
};

// Reads a fixed allowlist of non-serial Android properties through an injected
// property reader. The property reader is responsible for obtaining values
// from the trusted Android property service.
class AndroidPropertyBootIdentitySource final : public IAndroidBootIdentitySource {
public:
    explicit AndroidPropertyBootIdentitySource(IAndroidSystemPropertyReader& reader)
        : reader_(reader) {}
    core::Result<AndroidBootIdentityEvidence> ReadBootIdentityEvidence() override;

private:
    IAndroidSystemPropertyReader& reader_;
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
