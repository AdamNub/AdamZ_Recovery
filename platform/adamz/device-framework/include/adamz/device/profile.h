#pragma once

#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::device {

struct PartitionProfile {
    std::string logical_name;
    std::string filesystem;
    std::string size_evidence;
    bool slot_aware{false};
    bool critical{false};
};

struct DeviceProfile {
    std::uint32_t schema_version{1};
    std::string manufacturer;
    std::string product;
    std::string codename;
    std::string hardware_family;
    std::string profile_revision;
    std::string evidence_bundle;
    std::vector<PartitionProfile> partitions;
    bool hardware_validated{false};
};

struct CompatibilityReport {
    bool profile_schema_valid{false};
    bool identity_match{false};
    std::vector<std::string> supported_capabilities;
    std::vector<std::string> unknown_capabilities;
    std::vector<std::string> blockers;
};

// Detection is informational, never authorization. A profile is not trusted
// for writes until its evidence and hardware validation have been reviewed.
}  // namespace adamz::device
