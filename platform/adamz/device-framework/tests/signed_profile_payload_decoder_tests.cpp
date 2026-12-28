#include <cassert>
#include <cstdint>
#include <utility>
#include <vector>

#include "adamz/device/signed_profile_payload_decoder.h"

namespace {
using namespace adamz::device;

class FakeTree final : public IDeviceTreeIdentitySource {
public:
    adamz::core::Result<DeviceTreeIdentityEvidence> ReadIdentityEvidence() override {
        return adamz::core::Result<DeviceTreeIdentityEvidence>::Success(
            {"Example Phone", {"vendor,board-x"}, "tree-fixture"});
    }
};
class FakeBoot final : public IAndroidBootIdentitySource {
public:
    adamz::core::Result<AndroidBootIdentityEvidence> ReadBootIdentityEvidence() override {
        return adamz::core::Result<AndroidBootIdentityEvidence>::Success(
            {"Acme", "Example Phone", "boardx", "soc-x1", "boot-fixture"});
    }
};
class AcceptFixtureSignature final : public IEd25519SignatureVerifier {
public:
    bool Verify(const std::vector<std::uint8_t>&,
                const std::vector<std::uint8_t>&,
                const std::vector<std::uint8_t>& signature) const override {
        return signature == std::vector<std::uint8_t>(64, 0x5a);
    }
};
void U16(std::vector<std::uint8_t>* out, std::uint16_t value) {
    out->push_back(static_cast<std::uint8_t>(value >> 8));
    out->push_back(static_cast<std::uint8_t>(value & 0xff));
}
void Field(std::vector<std::uint8_t>* out, const char* value) {
    std::size_t size = 0;
    while (value[size] != '\0') ++size;
    U16(out, static_cast<std::uint16_t>(size));
    out->insert(out->end(), value, value + size);
}
std::vector<std::uint8_t> Payload(std::uint16_t version = 1) {
    std::vector<std::uint8_t> out{
        'A','Z','P','F',0,static_cast<std::uint8_t>(version),0,1};
    const char* fields[] = {
        "vendor,board-x", "Example Phone", "Acme", "Example Phone",
        "boardx", "soc-x1", "Acme", "Example Phone", "boardx",
        "acme:boardx:soc-x1", "profile:boardx:v1"
    };
    for (const char* field : fields) Field(&out, field);
    if (version == 2) {
        Field(&out, "misc");
        Field(&out, "2048");
        Field(&out, "32");
        Field(&out, "aosp-bc-v1");
    }
    return out;
}
VerifiedDeviceProfilePayload Authenticated(const std::vector<std::uint8_t>& bytes) {
    AcceptFixtureSignature crypto;
    SignedDeviceProfileBundleVerifier verifier(
        crypto, {{"fixture-key", std::vector<std::uint8_t>(32, 0x11), false}});
    auto result = verifier.Verify({"fixture-key", bytes,
                                  std::vector<std::uint8_t>(64, 0x5a)});
    assert(result.ok());
    return std::move(result.value());
}
}  // namespace

int main() {
    SignedDeviceProfilePayloadDecoder decoder;
    auto v1 = Authenticated(Payload());
    auto decoded = decoder.Decode(v1);
    assert(decoded.ok() && decoded.value().size() == 1);
    assert(decoded.value()[0].codename == "boardx");
    assert(decoded.value()[0].hardware_id == "acme:boardx:soc-x1");
    assert(!decoder.DecodeBootControlRegions(v1).ok());

    auto v2 = Authenticated(Payload(2));
    auto v2_rules = decoder.Decode(v2);
    assert(v2_rules.ok() && v2_rules.value().size() == 1);
    auto regions = decoder.DecodeBootControlRegions(v2);
    assert(regions.ok() && regions.value().size() == 1);
    assert(regions.value()[0].hardware_id == "acme:boardx:soc-x1");
    assert(regions.value()[0].profile_reference == "profile:boardx:v1");
    assert(regions.value()[0].source_partition == "misc");
    assert(regions.value()[0].byte_offset == 2048);
    assert(regions.value()[0].byte_length == 32);

    auto malformed_length = Payload(2);
    // The final four fields are partition, offset, length, and evidence.
    // Replace the length text "32" with "64" without changing its encoding.
    const std::size_t length_text = malformed_length.size() - 12 - 4 + 2;
    malformed_length[length_text] = '6';
    assert(!decoder.Decode(Authenticated(malformed_length)).ok());

    auto noncanonical_offset = Payload(2);
    // Offset text "2048" starts after the final three preceding fields.
    const std::size_t offset_text = noncanonical_offset.size() - 12 - 4 - 6 + 2;
    noncanonical_offset[offset_text] = '0';
    assert(!decoder.Decode(Authenticated(noncanonical_offset)).ok());

    FakeTree tree;
    FakeBoot boot;
    SignedProfileBoundDeviceIdentityVerifier identity_verifier(tree, boot, v1);
    auto identity = identity_verifier.QueryVerifiedIdentity();
    assert(identity.ok() && identity.value().verified);
    assert(identity.value().codename == "boardx");

    auto truncated = Payload();
    truncated.pop_back();
    assert(!decoder.Decode(Authenticated(truncated)).ok());
    auto trailing = Payload();
    trailing.push_back(0);
    assert(!decoder.Decode(Authenticated(trailing)).ok());
    auto bad_version = Payload();
    bad_version[5] = 3;
    assert(!decoder.Decode(Authenticated(bad_version)).ok());
    auto bad_count = Payload();
    bad_count[7] = 0;
    assert(!decoder.Decode(Authenticated(bad_count)).ok());
    return 0;
}
