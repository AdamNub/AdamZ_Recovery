#include "adamz/device/device_identity_verifier.h"

namespace adamz::device {
namespace {

core::Error PropertyError(const std::string& name, const std::string& detail) {
    return {core::ErrorCode::kPreconditionFailed,
            "Required Android identity property " + name + " " + detail,
            "android-boot-properties", false, false};
}

bool ValidPropertyValue(const std::string& value) {
    if (value.empty() || value.size() > 256) return false;
    for (unsigned char ch : value) {
        if (ch < 0x20 || ch == 0x7f) return false;
    }
    return true;
}

core::Result<std::string> ReadRequired(
    IAndroidSystemPropertyReader& reader, const std::string& name) {
    auto value = reader.ReadProperty(name);
    if (!value.ok()) return core::Result<std::string>::Failure(value.error());
    if (!ValidPropertyValue(value.value())) {
        return core::Result<std::string>::Failure(
            PropertyError(name, "is empty or malformed"));
    }
    return core::Result<std::string>::Success(value.value());
}

}  // namespace

core::Result<AndroidBootIdentityEvidence>
AndroidPropertyBootIdentitySource::ReadBootIdentityEvidence() {
    // Deliberately fixed keys: no serial number, IMEI, MAC address or user data.
    auto manufacturer = ReadRequired(reader_, "ro.product.manufacturer");
    if (!manufacturer.ok())
        return core::Result<AndroidBootIdentityEvidence>::Failure(manufacturer.error());
    auto product = ReadRequired(reader_, "ro.product.model");
    if (!product.ok())
        return core::Result<AndroidBootIdentityEvidence>::Failure(product.error());
    auto device = ReadRequired(reader_, "ro.product.device");
    if (!device.ok())
        return core::Result<AndroidBootIdentityEvidence>::Failure(device.error());
    auto hardware = ReadRequired(reader_, "ro.hardware");
    if (!hardware.ok())
        return core::Result<AndroidBootIdentityEvidence>::Failure(hardware.error());

    AndroidBootIdentityEvidence evidence;
    evidence.manufacturer = std::move(manufacturer.value());
    evidence.product = std::move(product.value());
    evidence.device = std::move(device.value());
    evidence.hardware = std::move(hardware.value());
    evidence.evidence_reference = "android-properties:ro.product.manufacturer+ro.product.model+ro.product.device+ro.hardware";
    return core::Result<AndroidBootIdentityEvidence>::Success(std::move(evidence));
}

}  // namespace adamz::device
