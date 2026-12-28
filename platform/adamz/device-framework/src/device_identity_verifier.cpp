#include "adamz/device/device_identity_verifier.h"

#include <set>
#include <utility>

namespace adamz::device {
namespace {

core::Error IdentityMismatch(const std::string& message) {
    return {core::ErrorCode::kDeviceIdentityMismatch, message,
            "cross-source-device-identity", false, false};
}

bool Complete(const DeviceIdentityProfileRule& rule) {
    return !rule.device_tree_compatible.empty() &&
           !rule.expected_model.empty() &&
           !rule.boot_manufacturer.empty() &&
           !rule.boot_product.empty() &&
           !rule.boot_device.empty() &&
           !rule.boot_hardware.empty() &&
           !rule.manufacturer.empty() &&
           !rule.product.empty() &&
           !rule.codename.empty() &&
           !rule.hardware_id.empty() &&
           !rule.profile_reference.empty();
}

bool Matches(const DeviceIdentityProfileRule& rule,
             const DeviceTreeIdentityEvidence& tree,
             const AndroidBootIdentityEvidence& boot) {
    bool compatible_match = false;
    for (const auto& compatible : tree.compatible) {
        if (compatible == rule.device_tree_compatible) {
            compatible_match = true;
            break;
        }
    }
    return compatible_match &&
           tree.model == rule.expected_model &&
           boot.manufacturer == rule.boot_manufacturer &&
           boot.product == rule.boot_product &&
           boot.device == rule.boot_device &&
           boot.hardware == rule.boot_hardware;
}

}  // namespace

core::Result<recovery::DeviceIdentity>
ProfileBoundDeviceIdentityVerifier::QueryVerifiedIdentity() {
    if (rules_.empty() || rules_.size() > 4096) {
        return core::Result<recovery::DeviceIdentity>::Failure(
            IdentityMismatch("No bounded reviewed device identity profile rules are configured"));
    }

    auto tree = device_tree_.ReadIdentityEvidence();
    if (!tree.ok()) {
        return core::Result<recovery::DeviceIdentity>::Failure(tree.error());
    }
    if (tree.value().model.empty() || tree.value().compatible.empty() ||
        tree.value().evidence_reference.empty()) {
        return core::Result<recovery::DeviceIdentity>::Failure(
            IdentityMismatch("Device-tree identity evidence is incomplete"));
    }

    auto boot = boot_.ReadBootIdentityEvidence();
    if (!boot.ok()) {
        return core::Result<recovery::DeviceIdentity>::Failure(boot.error());
    }
    if (boot.value().manufacturer.empty() || boot.value().product.empty() ||
        boot.value().device.empty() || boot.value().hardware.empty() ||
        boot.value().evidence_reference.empty()) {
        return core::Result<recovery::DeviceIdentity>::Failure(
            IdentityMismatch("Android boot identity evidence is incomplete"));
    }

    std::set<std::string> profile_references;
    std::set<std::string> compatible_keys;
    for (const auto& rule : rules_) {
        if (!Complete(rule) ||
            !profile_references.insert(rule.profile_reference).second ||
            !compatible_keys.insert(rule.device_tree_compatible).second) {
            return core::Result<recovery::DeviceIdentity>::Failure(
                IdentityMismatch("Reviewed identity profile rules are incomplete or ambiguous"));
        }
    }

    const DeviceIdentityProfileRule* matched = nullptr;
    for (const auto& rule : rules_) {
        if (!Matches(rule, tree.value(), boot.value())) continue;
        if (matched != nullptr) {
            return core::Result<recovery::DeviceIdentity>::Failure(
                IdentityMismatch("Multiple device identity profile rules matched"));
        }
        matched = &rule;
    }
    if (matched == nullptr) {
        return core::Result<recovery::DeviceIdentity>::Failure(
            IdentityMismatch("Device-tree and Android boot properties match no reviewed profile"));
    }

    recovery::DeviceIdentity identity;
    identity.manufacturer = matched->manufacturer;
    identity.product = matched->product;
    identity.codename = matched->codename;
    identity.hardware_id = matched->hardware_id;
    identity.verified = true;
    return core::Result<recovery::DeviceIdentity>::Success(std::move(identity));
}

}  // namespace adamz::device
