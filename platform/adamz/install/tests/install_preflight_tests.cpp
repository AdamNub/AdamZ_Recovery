#include "adamz/install/install_preflight.h"

#include <cstdlib>
#include <iostream>

using namespace adamz;

namespace {
void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
const std::string kDigest(64, 'a');

class FakeVerifier final : public install::IPackageSignatureVerifier {
public:
    bool valid{true};
    core::Result<install::PackageSignatureEvidence> Verify(
        const std::string&, const std::string& digest, const std::string&) override {
        return core::Result<install::PackageSignatureEvidence>::Success(
            {valid, digest, "test-key", "test-signature-evidence"});
    }
};

install::InstallDeviceSnapshot Device() {
    install::InstallDeviceSnapshot d;
    d.identity = {"Acme", "Device", "device", "acme/device", true};
    d.catalog_generation = 7;
    d.slot_scheme = device::SlotScheme::kAb;
    d.active_slot = "a";
    d.available_slots = {"a", "b"};
    d.slotted_partition_bases = {"boot", "vendor_boot"};
    d.partitions = {
        {"boot_a", 16 * 1024 * 1024, "raw", false, true, "map-a"},
        {"boot_b", 16 * 1024 * 1024, "raw", false, true, "map-b"},
        {"vendor", 64 * 1024 * 1024, "raw", false, true, "map-v"},
    };
    return d;
}

install::InstallPackageDescriptor Package() {
    install::InstallPackageDescriptor p;
    p.package_reference = "opaque-package";
    p.manifest_reference = "opaque-manifest";
    p.signature_reference = "opaque-signature";
    p.package_sha256 = kDigest;
    p.manifest.format_version = 1;
    p.manifest.package_id = "system-update";
    p.manifest.supported_hardware_ids = {"acme/device"};
    p.manifest.payloads = {{"boot", "b", 1024, kDigest},
                           {"vendor", std::nullopt, 2048, kDigest}};
    return p;
}
}  // namespace

int main() {
    FakeVerifier verifier;
    install::InstallPreflightValidator validator(verifier);
    auto device = Device();
    auto package = Package();

    auto valid = validator.Validate(device, package);
    Check(valid.ok(), "valid package preflight");
    Check(valid.value().targets.size() == 2, "target inventory");
    Check(valid.value().targets[0].partition == "boot_b", "inactive slot target");
    Check(valid.value().total_payload_bytes == 3072, "payload byte total");
    Check(!valid.value().writes_permitted, "preflight never permits writes");

    verifier.valid = false;
    Check(!validator.Validate(device, package).ok(), "invalid signature rejected");
    verifier.valid = true;

    auto wrong_device = device;
    wrong_device.identity.hardware_id = "other/device";
    Check(!validator.Validate(wrong_device, package).ok(), "wrong device rejected");

    auto active_slot = Package();
    active_slot.manifest.payloads[0].target_slot = "a";
    Check(!validator.Validate(device, active_slot).ok(), "active slot target rejected");

    auto too_large = Package();
    too_large.manifest.payloads[0].image_size_bytes = 99 * 1024 * 1024;
    Check(!validator.Validate(device, too_large).ok(), "oversized image rejected");

    auto duplicate = Package();
    duplicate.manifest.payloads.push_back(duplicate.manifest.payloads[0]);
    Check(!validator.Validate(device, duplicate).ok(), "duplicate target rejected");

    auto bad_digest = Package();
    bad_digest.manifest.payloads[0].sha256 = "xyz";
    Check(!validator.Validate(device, bad_digest).ok(), "malformed digest rejected");

    auto no_identity = device;
    no_identity.identity.verified = false;
    Check(!validator.Validate(no_identity, package).ok(), "unverified identity rejected");

    std::cout << "All install preflight tests passed\n";
    return 0;
}
