#include <cassert>

#include "adamz/backup/backup_preflight.h"

int main() {
    using namespace adamz::backup;
    BackupDeviceSnapshot device;
    device.identity.hardware_id = "realme-rmx";
    device.identity.verified = true;
    device.catalog_generation = 7;
    device.partitions = {
        {"boot", 4096, "raw", false, false, "evidence-boot"},
        {"vendor_boot", 8192, "raw", false, false, "evidence-vendor"},
        {"userdata", 16384, "f2fs", true, true, "evidence-data"},
    };

    BackupPreflightValidator validator;
    BackupPlan plan{"opaque-destination-1", {"boot", "vendor_boot"}, false};
    auto create = validator.ValidateCreate(device, plan);
    assert(create.ok());
    assert(create.value().expected_bytes == 12288);
    assert(create.value().catalog_generation == 7);

    auto duplicate = plan;
    duplicate.logical_partitions = {"boot", "boot"};
    assert(!validator.ValidateCreate(device, duplicate).ok());
    auto unknown = plan;
    unknown.logical_partitions = {"super-secret"};
    assert(!validator.ValidateCreate(device, unknown).ok());
    auto encrypted = plan;
    encrypted.encrypt = true;
    assert(!validator.ValidateCreate(device, encrypted).ok());
    auto unverified = device;
    unverified.identity.verified = false;
    assert(!validator.ValidateCreate(unverified, plan).ok());

    BackupManifest manifest;
    manifest.device_identity = "realme-rmx";
    manifest.created_at_utc = "2026-12-28T14:30:00Z";
    manifest.items = {
        {"boot", 4096, std::string(64, 'a')},
        {"vendor_boot", 8192, std::string(64, 'b')},
    };
    auto invalid_calendar = manifest;
    invalid_calendar.created_at_utc = "2026-02-29T14:30:00Z";
    assert(!validator.ValidateRestore(device, invalid_calendar, {"boot"}, true).ok());
    auto invalid_clock = manifest;
    invalid_clock.created_at_utc = "2026-12-28T24:00:00Z";
    assert(!validator.ValidateRestore(device, invalid_clock, {"boot"}, true).ok());
    auto leap_day = manifest;
    leap_day.created_at_utc = "2024-02-29T23:59:59Z";
    assert(validator.ValidateRestore(device, leap_day, {"boot"}, true).ok());

    auto metadata_only = validator.ValidateRestore(device, manifest, {"boot"}, false);
    assert(metadata_only.ok() && !metadata_only.value().integrity_verified);
    auto restore = validator.ValidateRestore(device, manifest, {"boot", "vendor_boot"}, true);
    assert(restore.ok());
    assert(restore.value().expected_bytes == 12288);
    assert(restore.value().integrity_verified);

    auto wrong_device = device;
    wrong_device.identity.hardware_id = "other-device";
    assert(!validator.ValidateRestore(wrong_device, manifest, {"boot"}, true).ok());
    auto wrong_size = device;
    wrong_size.partitions[0].size_bytes = 8192;
    assert(!validator.ValidateRestore(wrong_size, manifest, {"boot"}, true).ok());
    auto ambiguous_catalog = device;
    ambiguous_catalog.partitions.push_back(ambiguous_catalog.partitions.front());
    assert(!validator.ValidateRestore(ambiguous_catalog, manifest, {"boot"}, true).ok());
    auto malformed = manifest;
    malformed.items[0].content_digest = "not-a-digest";
    assert(!validator.ValidateRestore(device, malformed, {"boot"}, true).ok());
    auto encrypted_manifest = manifest;
    encrypted_manifest.encrypted = true;
    encrypted_manifest.crypto_profile = "vault-v1";
    assert(!validator.ValidateRestore(device, encrypted_manifest, {"boot"}, true).ok());
    assert(!validator.ValidateRestore(device, manifest, {"boot", "boot"}, true).ok());
    return 0;
}
