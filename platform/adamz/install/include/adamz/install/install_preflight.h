#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "adamz/core/types.h"
#include "adamz/device/slot_topology.h"
#include "adamz/recovery/bridge.h"

namespace adamz::install {

struct InstallPayload {
    std::string partition_base;
    std::optional<std::string> target_slot;
    std::uint64_t image_size_bytes{0};
    std::string sha256;
};

struct InstallPackageManifest {
    std::uint32_t format_version{0};
    std::string package_id;
    std::vector<std::string> supported_hardware_ids;
    std::vector<InstallPayload> payloads;
};

struct InstallPackageDescriptor {
    std::string package_reference;
    std::string manifest_reference;
    std::string signature_reference;
    std::string package_sha256;
    InstallPackageManifest manifest;
};

struct PackageSignatureEvidence {
    bool valid{false};
    std::string signed_digest;
    std::string signer_key_id;
    std::string evidence_reference;
};

// A production implementation must verify the package bytes and signature
// against a pinned trust policy. A caller-provided boolean is not evidence.
class IPackageSignatureVerifier {
public:
    virtual ~IPackageSignatureVerifier() = default;
    virtual core::Result<PackageSignatureEvidence> Verify(
        const std::string& package_reference,
        const std::string& package_sha256,
        const std::string& signature_reference) = 0;
};

struct InstallDeviceSnapshot {
    recovery::DeviceIdentity identity;
    std::uint64_t catalog_generation{0};
    std::vector<recovery::PartitionInfo> partitions;
    device::SlotScheme slot_scheme{device::SlotScheme::kNonA};
    std::string active_slot;
    std::vector<std::string> available_slots;
    std::vector<std::string> slotted_partition_bases;
};

struct InstallPayloadTarget {
    std::string partition;
    std::string slot;
    std::uint64_t image_size_bytes{0};
};

struct InstallPreflightResult {
    std::string hardware_id;
    std::uint64_t catalog_generation{0};
    std::string package_id;
    std::string package_sha256;
    std::string signer_key_id;
    std::string signature_evidence_reference;
    std::vector<InstallPayloadTarget> targets;
    std::uint64_t total_payload_bytes{0};
    bool writes_permitted{false};
};

// Metadata-only validation. This class never opens a package, hashes bytes,
// writes partitions, changes slots, consumes approval, or starts installation.
class InstallPreflightValidator final {
public:
    explicit InstallPreflightValidator(IPackageSignatureVerifier& verifier)
        : verifier_(verifier) {}

    core::Result<InstallPreflightResult> Validate(
        const InstallDeviceSnapshot& device,
        const InstallPackageDescriptor& package);

private:
    IPackageSignatureVerifier& verifier_;
};

}  // namespace adamz::install
