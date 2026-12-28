#include "adamz/device/bionic_system_property_reader.h"

#include <sys/system_properties.h>

#include <array>
#include <cstring>

namespace adamz::device {

core::Result<std::string>
BionicSystemPropertyReader::ReadProperty(const std::string& name) {
    // Restrict callers to the four identity properties used by the adapter.
    if (name != "ro.product.manufacturer" &&
        name != "ro.product.model" &&
        name != "ro.product.device" &&
        name != "ro.hardware") {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kPolicyDenied,
             "Android property is outside the identity reader allowlist",
             "bionic-system-property-reader", false, false});
    }

    std::array<char, PROP_VALUE_MAX> value{};
    const int length = __system_property_get(name.c_str(), value.data());
    if (length <= 0 || static_cast<std::size_t>(length) >= value.size()) {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kPreconditionFailed,
             "Required Android identity property is unavailable",
             "bionic-system-property-reader", false, false});
    }
    return core::Result<std::string>::Success(
        std::string(value.data(), static_cast<std::size_t>(length)));
}

}  // namespace adamz::device
