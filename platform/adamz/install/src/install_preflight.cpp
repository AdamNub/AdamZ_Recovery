#include "adamz/install/install_preflight.h"

#include <algorithm>
#include <cctype>
#include <limits>
#include <set>

namespace adamz::install {
namespace {

core::Error Denied(core::ErrorCode code, const std::string& message) {
    return {code, message, "install-preflight", false, false};
}

bool IsHexDigest(const std::string& value) {
    return value.size() == 64 &&
        std::all_of(value.begin(), value.end(), [](unsigned char c) {
            return std::isxdigit(c) != 0;
        });
}

bool IsSafeName(const std::string& value) {
    if (value.empty() || value.size() > 96) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
    });
}

bool Contains(const std::vector<std::string>& values, const std::string& value) {
    return std::find(values.begin(), values.end(), value) != values.end();
}

}  // namespace

core::Result<InstallPreflightResult> InstallPreflightValidator::Validate(
    const InstallDeviceSnapshot& device,
    const InstallPackageDescriptor& package) {
    if (!device.identity.verified || device.identity.hardware_id.empty() ||
        device.catalog_generation == 0 || device.partitions.empty()) {
        return core::Result<InstallPreflightResult>::Failure(
            Denied(core::ErrorCode::kPreconditionFailed,
                   "A fresh verified device identity and partition catalog are required"));
    }
    if (package.package_reference.empty() || package.package_reference.size() > 512 ||
        package.manifest_reference.empty() || package.manifest_reference.size() > 512 ||
        package.signature_reference.empty() || package.signature_reference.size() > 512 ||
        !IsHexDigest(package.package_sha256)) {
        return core::Result<InstallPreflightResult>::Failure(
            Denied(core::ErrorCode::kInvalidArgument, "Package references or digest are invalid"));
    }
    if (package.manifest.format_version != 1 ||
        !IsSafeName(package.manifest.package_id) ||
        package.manifest.payloads.empty() || package.manifest.payloads.size() > 128 ||
        package.manifest.supported_hardware_ids.empty() ||
        package.manifest.supported_hardware_ids.size() > 128) {
        return core::Result<InstallPreflightResult>::Failure(
            Denied(core::ErrorCode::kInvalidArgument, "Unsupported or malformed package manifest"));
    }
    if (!Contains(package.manifest.supported_hardware_ids, device.identity.hardware_id)) {
        return core::Result<InstallPreflightResult>::Failure(
            Denied(core::ErrorCode::kDeviceIdentityMismatch,
                   "Package does not declare support for this verified hardware ID"));
    }

    auto signature = verifier_.Verify(package.package_reference,
                                      package.package_sha256,
                                      package.signature_reference);
    if (!signature.ok() || !signature.value().valid ||
        signature.value().signed_digest != package.package_sha256 ||
        signature.value().signer_key_id.empty() ||
        signature.value().evidence_reference.empty()) {
        return core::Result<InstallPreflightResult>::Failure(
            Denied(core::ErrorCode::kSignatureInvalid,
                   "Package signature verification failed or lacks trusted evidence"));
    }

    InstallPreflightResult result;
    result.hardware_id = device.identity.hardware_id;
    result.catalog_generation = device.catalog_generation;
    result.package_id = package.manifest.package_id;
    result.package_sha256 = package.package_sha256;
    result.signer_key_id = signature.value().signer_key_id;
    result.signature_evidence_reference = signature.value().evidence_reference;

    std::set<std::string> seen;
    std::uint64_t total = 0;
    for (const auto& payload : package.manifest.payloads) {
        if (!IsSafeName(payload.partition_base) || payload.image_size_bytes == 0 ||
            !IsHexDigest(payload.sha256)) {
            return core::Result<InstallPreflightResult>::Failure(
                Denied(core::ErrorCode::kInvalidArgument, "Payload metadata is malformed"));
        }

        std::string target_name = payload.partition_base;
        std::string target_slot;
        const bool slotted = Contains(device.slotted_partition_bases, payload.partition_base);
        if (slotted) {
            if (device.slot_scheme == device::SlotScheme::kNonA ||
                device.available_slots.size() < 2 || device.active_slot.empty()) {
                return core::Result<InstallPreflightResult>::Failure(
                    Denied(core::ErrorCode::kPreconditionFailed,
                           "Slot topology is incomplete for a slotted payload"));
            }
            if (!payload.target_slot || !Contains(device.available_slots, *payload.target_slot) ||
                *payload.target_slot == device.active_slot) {
                return core::Result<InstallPreflightResult>::Failure(
                    Denied(core::ErrorCode::kPolicyDenied,
                           "Slotted payloads must target a verified inactive slot"));
            }
            target_slot = *payload.target_slot;
            target_name += "_" + target_slot;
        } else if (payload.target_slot) {
            return core::Result<InstallPreflightResult>::Failure(
                Denied(core::ErrorCode::kInvalidArgument,
                       "A slot was specified for a partition not declared slotted"));
        }

        if (!seen.insert(target_name).second) {
            return core::Result<InstallPreflightResult>::Failure(
                Denied(core::ErrorCode::kInvalidArgument, "Duplicate payload target"));
        }
        const auto partition = std::find_if(
            device.partitions.begin(), device.partitions.end(),
            [&target_name](const recovery::PartitionInfo& item) {
                return item.logical_name == target_name;
            });
        if (partition == device.partitions.end() || !partition->writable ||
            partition->size_bytes == 0 || payload.image_size_bytes > partition->size_bytes) {
            return core::Result<InstallPreflightResult>::Failure(
                Denied(core::ErrorCode::kPreconditionFailed,
                       "Payload target is missing, not writable, or too small"));
        }
        if (payload.image_size_bytes > std::numeric_limits<std::uint64_t>::max() - total) {
            return core::Result<InstallPreflightResult>::Failure(
                Denied(core::ErrorCode::kInvalidArgument, "Payload size total overflows"));
        }
        total += payload.image_size_bytes;
        result.targets.push_back({target_name, target_slot, payload.image_size_bytes});
    }
    result.total_payload_bytes = total;
    // Deliberately false until a trusted writer, authorization flow and
    // recovery/rollback behavior are qualified on supported hardware.
    result.writes_permitted = false;
    return core::Result<InstallPreflightResult>::Success(std::move(result));
}

}  // namespace adamz::install
