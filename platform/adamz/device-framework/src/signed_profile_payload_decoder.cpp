#include "adamz/device/signed_profile_payload_decoder.h"

#include <cstddef>
#include <cstdint>
#include <limits>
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
        if (!out || offset_ > bytes_.size() || bytes_.size() - offset_ < 2) return false;
        *out = static_cast<std::uint16_t>(
            (static_cast<std::uint16_t>(bytes_[offset_]) << 8) |
            static_cast<std::uint16_t>(bytes_[offset_ + 1]));
        offset_ += 2;
        return true;
    }
    bool ReadString(std::string* out) {
        std::uint16_t length = 0;
        if (!out || !ReadU16(&length) || length == 0 || length > 256 ||
            offset_ > bytes_.size() || bytes_.size() - offset_ < length) return false;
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

bool ParseUnsigned(const std::string& value, std::uint64_t* out) {
    if (!out || value.empty() || (value.size() > 1 && value[0] == '0')) return false;
    std::uint64_t parsed = 0;
    for (unsigned char ch : value) {
        if (ch < '0' || ch > '9') return false;
        const std::uint64_t digit = ch - '0';
        if (parsed > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) return false;
        parsed = parsed * 10 + digit;
    }
    *out = parsed;
    return true;
}

struct DecodedPayload {
    std::uint16_t version{0};
    std::vector<DeviceIdentityProfileRule> rules;
    std::vector<BootControlRegionProfile> boot_regions;
};

core::Result<DecodedPayload> Parse(const VerifiedDeviceProfilePayload& payload) {
    const auto& bytes = payload.bytes();
    constexpr std::size_t kHeaderBytes = 8;
    constexpr std::size_t kMaxProfiles = 4096;
    if (bytes.size() < kHeaderBytes || bytes.size() > 1024 * 1024 ||
        bytes[0] != 'A' || bytes[1] != 'Z' || bytes[2] != 'P' ||
        bytes[3] != 'F' || bytes[4] != 0 || (bytes[5] != 1 && bytes[5] != 2)) {
        return core::Result<DecodedPayload>::Failure(
            DecodeError("Profile payload magic, version, or size is invalid"));
    }

    Reader reader(bytes);
    std::uint8_t ignored = 0;
    for (int i = 0; i < 6; ++i) {
        if (!reader.ReadU8(&ignored)) {
            return core::Result<DecodedPayload>::Failure(
                DecodeError("Profile payload header is truncated"));
        }
    }
    std::uint16_t count = 0;
    if (!reader.ReadU16(&count) || count == 0 || count > kMaxProfiles) {
        return core::Result<DecodedPayload>::Failure(
            DecodeError("Profile count is zero or exceeds the limit"));
    }

    DecodedPayload decoded;
    decoded.version = bytes[5];
    decoded.rules.reserve(count);
    std::set<std::string> profile_refs;
    std::set<std::string> compatible_ids;
    for (std::uint16_t i = 0; i < count; ++i) {
        DeviceIdentityProfileRule rule;
        if (!ReadRule(reader, &rule)) {
            return core::Result<DecodedPayload>::Failure(
                DecodeError("Profile identity record is truncated or invalid"));
        }
        if (!profile_refs.insert(rule.profile_reference).second ||
            !compatible_ids.insert(rule.device_tree_compatible).second) {
            return core::Result<DecodedPayload>::Failure(
                DecodeError("Profile payload contains duplicate profile or compatible identifiers"));
        }
        if (decoded.version == 2) {
            std::string partition, offset_text, length_text, evidence;
            std::uint64_t offset = 0, length = 0;
            if (!reader.ReadString(&partition) || !reader.ReadString(&offset_text) ||
                !reader.ReadString(&length_text) || !reader.ReadString(&evidence) ||
                !ParseUnsigned(offset_text, &offset) || !ParseUnsigned(length_text, &length) ||
                length != kBootloaderControlV1Size || partition.size() > 128 ||
                evidence.size() > 256 || offset > std::numeric_limits<std::uint64_t>::max() - length) {
                return core::Result<DecodedPayload>::Failure(
                    DecodeError("AZPF v2 boot-control region fields are invalid"));
            }
            decoded.boot_regions.push_back({
                rule.hardware_id, rule.profile_reference, partition, offset,
                static_cast<std::uint32_t>(length), evidence});
        }
        decoded.rules.push_back(std::move(rule));
    }
    if (!reader.AtEnd()) {
        return core::Result<DecodedPayload>::Failure(
            DecodeError("Profile payload contains trailing or non-canonical bytes"));
    }
    return core::Result<DecodedPayload>::Success(std::move(decoded));
}

}  // namespace

core::Result<std::vector<DeviceIdentityProfileRule>>
SignedDeviceProfilePayloadDecoder::Decode(
    const VerifiedDeviceProfilePayload& payload) const {
    auto decoded = Parse(payload);
    if (!decoded.ok()) {
        return core::Result<std::vector<DeviceIdentityProfileRule>>::Failure(decoded.error());
    }
    return core::Result<std::vector<DeviceIdentityProfileRule>>::Success(
        std::move(decoded.value().rules));
}

core::Result<std::vector<BootControlRegionProfile>>
SignedDeviceProfilePayloadDecoder::DecodeBootControlRegions(
    const VerifiedDeviceProfilePayload& payload) const {
    auto decoded = Parse(payload);
    if (!decoded.ok()) {
        return core::Result<std::vector<BootControlRegionProfile>>::Failure(decoded.error());
    }
    if (decoded.value().version != 2) {
        return core::Result<std::vector<BootControlRegionProfile>>::Failure(
            DecodeError("AZPF v1 contains no authenticated boot-control region descriptors"));
    }
    return core::Result<std::vector<BootControlRegionProfile>>::Success(
        std::move(decoded.value().boot_regions));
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
