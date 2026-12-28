#include "adamz/device/signed_profile_payload_decoder.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <utility>

namespace adamz::device {
namespace {

core::Error DecodeError(const std::string& message) {
    return {core::ErrorCode::kPreconditionFailed, message,
            "signed-profile-payload-decoder", false, false};
}

class Reader {
public:
    explicit Reader(const std::vector<std::uint8_t>& bytes) : bytes_(bytes) {}
    bool ReadU8(std::uint8_t* out) {
        if (!out || offset_ >= bytes_.size()) return false;
        *out = bytes_[offset_++];
        return true;
    }
    bool ReadU16(std::uint16_t* out) {
        if (!out || bytes_.size() - offset_ < 2) return false;
        *out = static_cast<std::uint16_t>(
            (static_cast<std::uint16_t>(bytes_[offset_]) << 8) |
            static_cast<std::uint16_t>(bytes_[offset_ + 1]));
        offset_ += 2;
        return true;
    }
    bool ReadString(std::string* out) {
        std::uint16_t length = 0;
        if (!out || !ReadU16(&length) || length == 0 || length > 256 ||
            bytes_.size() - offset_ < length) return false;
        std::string value(bytes_.begin() + static_cast<std::ptrdiff_t>(offset_),
                          bytes_.begin() + static_cast<std::ptrdiff_t>(offset_ + length));
        offset_ += length;
        for (unsigned char ch : value) {
            if (ch < 0x20 || ch > 0x7e) return false;
        }
        *out = std::move(value);
        return true;
    }
    bool AtEnd() const { return offset_ == bytes_.size(); }
private:
    const std::vector<std::uint8_t>& bytes_;
    std::size_t offset_{0};
};

bool ReadRule(Reader& reader, DeviceIdentityProfileRule* rule) {
    return reader.ReadString(&rule->device_tree_compatible) &&
           reader.ReadString(&rule->expected_model) &&
           reader.ReadString(&rule->boot_manufacturer) &&
           reader.ReadString(&rule->boot_product) &&
           reader.ReadString(&rule->boot_device) &&
           reader.ReadString(&rule->boot_hardware) &&
           reader.ReadString(&rule->manufacturer) &&
           reader.ReadString(&rule->product) &&
           reader.ReadString(&rule->codename) &&
           reader.ReadString(&rule->hardware_id) &&
           reader.ReadString(&rule->profile_reference);
}

}  // namespace

core::Result<std::vector<DeviceIdentityProfileRule>>
SignedDeviceProfilePayloadDecoder::Decode(
    const VerifiedDeviceProfilePayload& payload) const {
    const auto& bytes = payload.bytes();
    constexpr std::size_t kHeaderBytes = 8;
    constexpr std::size_t kMaxProfiles = 4096;
    if (bytes.size() < kHeaderBytes || bytes.size() > 1024 * 1024 ||
        bytes[0] != 'A' || bytes[1] != 'Z' || bytes[2] != 'P' ||
        bytes[3] != 'F' || bytes[4] != 0 || bytes[5] != 1) {
        return core::Result<std::vector<DeviceIdentityProfileRule>>::Failure(
            DecodeError("Profile payload magic, version, or size is invalid"));
    }

    Reader reader(bytes);
    std::uint8_t ignored = 0;
    for (int i = 0; i < 6; ++i) {
        if (!reader.ReadU8(&ignored)) {
            return core::Result<std::vector<DeviceIdentityProfileRule>>::Failure(
                DecodeError("Profile payload header is truncated"));
        }
    }
    std::uint16_t count = 0;
    if (!reader.ReadU16(&count) || count == 0 || count > kMaxProfiles) {
        return core::Result<std::vector<DeviceIdentityProfileRule>>::Failure(
            DecodeError("Profile count is zero or exceeds the limit"));
    }

    std::vector<DeviceIdentityProfileRule> rules;
    rules.reserve(count);
    std::set<std::string> profile_refs;
    std::set<std::string> compatible_ids;
    for (std::uint16_t i = 0; i < count; ++i) {
        DeviceIdentityProfileRule rule;
        if (!ReadRule(reader, &rule)) {
            return core::Result<std::vector<DeviceIdentityProfileRule>>::Failure(
                DecodeError("Profile record is truncated or contains an invalid field"));
        }
        if (!profile_refs.insert(rule.profile_reference).second ||
            !compatible_ids.insert(rule.device_tree_compatible).second) {
            return core::Result<std::vector<DeviceIdentityProfileRule>>::Failure(
                DecodeError("Profile payload contains duplicate profile or compatible identifiers"));
        }
        rules.push_back(std::move(rule));
    }
    if (!reader.AtEnd()) {
        return core::Result<std::vector<DeviceIdentityProfileRule>>::Failure(
            DecodeError("Profile payload contains trailing or non-canonical bytes"));
    }
    return core::Result<std::vector<DeviceIdentityProfileRule>>::Success(std::move(rules));
}

SignedProfileBoundDeviceIdentityVerifier::SignedProfileBoundDeviceIdentityVerifier(
    IDeviceTreeIdentitySource& device_tree,
    IAndroidBootIdentitySource& boot,
    const VerifiedDeviceProfilePayload& authenticated_payload)
    : device_tree_(device_tree), boot_(boot),
      decoded_profiles_(SignedDeviceProfilePayloadDecoder().Decode(authenticated_payload)) {}

core::Result<recovery::DeviceIdentity>
SignedProfileBoundDeviceIdentityVerifier::QueryVerifiedIdentity() {
    if (!decoded_profiles_.ok()) {
        return core::Result<recovery::DeviceIdentity>::Failure(decoded_profiles_.error());
    }
    ProfileBoundDeviceIdentityVerifier verifier(
        device_tree_, boot_, decoded_profiles_.value());
    return verifier.QueryVerifiedIdentity();
}

}  // namespace adamz::device
