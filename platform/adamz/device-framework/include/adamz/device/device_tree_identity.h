#pragma once

#include <string>
#include <utility>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::device {

// Raw, read-only device-tree identity evidence. This is intentionally not a
// DeviceIdentity and cannot be used as verified hardware identity by itself.
struct DeviceTreeIdentityEvidence {
    std::string model;
    std::vector<std::string> compatible;
    std::string evidence_reference;
};

class IDeviceTreeIdentitySource {
public:
    virtual ~IDeviceTreeIdentitySource() = default;
    virtual core::Result<DeviceTreeIdentityEvidence> ReadIdentityEvidence() = 0;
};

// Reads the standard flattened-device-tree model and compatible properties.
// It never sets a verified flag and never derives a trusted codename.
class PosixDeviceTreeIdentitySource final : public IDeviceTreeIdentitySource {
public:
    explicit PosixDeviceTreeIdentitySource(
        std::string device_tree_root = "/proc/device-tree")
        : device_tree_root_(std::move(device_tree_root)) {}

    core::Result<DeviceTreeIdentityEvidence> ReadIdentityEvidence() override;

private:
    std::string device_tree_root_;
};

}  // namespace adamz::device
