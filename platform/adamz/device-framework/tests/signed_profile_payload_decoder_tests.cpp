#include <cassert>
#include <cstdint>
#include <vector>
#include <utility>

#include "adamz/device/signed_profile_payload_decoder.h"

namespace {

class FakeTree final : public adamz::device::IDeviceTreeIdentitySource {
public:
    adamz::core::Result<adamz::device::DeviceTreeIdentityEvidence>
    ReadIdentityEvidence() override {
        return adamz::core::Result<adamz::device::DeviceTreeIdentityEvidence>::Success(
            {"Example Phone", {"vendor,board-x"}, "tree-fixture"});
    }
};

class FakeBoot final : public adamz::device::IAndroidBootIdentitySource {
public:
    adamz::core::Result<adamz::device::AndroidBootIdentityEvidence>
    ReadBootIdentityEvidence() override {
        return adamz::core::Result<adamz::device::AndroidBootIdentityEvidence>::Success(
            {"Acme", "Example Phone", "boardx", "soc-x1", "boot-fixture"});
    }
};

class AcceptFixtureSignature final : public adamz::device::IEd25519SignatureVerifier {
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
    std::vector<std::uint8_t> out{'A','Z','P','F',0,static_cast<std::uint8_t>(version),0,1};
    const char* fields[] = {
        "vendor,board-x", "Example Phone", "Acme", "Example Phone",
        "boardx", "soc-x1", "Acme", "Example Phone", "boardx",
        "acme:boardx:soc-x1", "profile:boardx:v1"
    };
    for (const char* field : fields) Field(&out, field);
    return out;
}
adamz::device::VerifiedDeviceProfilePayload Authenticated(
    const std::vector<std::uint8_t>& bytes) {
    AcceptFixtureSignature crypto;
    adamz::device::SignedDeviceProfileBundleVerifier verifier(
        crypto, {{"fixture-key", std::vector<std::uint8_t>(32, 0x11), false}});
    auto result = verifier.Verify({"fixture-key", bytes,
                                  std::vector<std::uint8_t>(64, 0x5a)});
    assert(result.ok());
    return std::move(result.value());
}

}  // namespace

int main() {
    using namespace adamz::device;
    SignedDeviceProfilePayloadDecoder decoder;
    auto decoded = decoder.Decode(Authenticated(Payload()));
    assert(decoded.ok());
    assert(decoded.value().size() == 1);
    assert(decoded.value()[0].codename == "boardx");
    assert(decoded.value()[0].hardware_id == "acme:boardx:soc-x1");\n\n    auto v2_payload = Authenticated(Payload(2));\n    auto v2_rules = decoder.Decode(v2_payload);\n    assert(v2_rules.ok() && v2_rules.value().size() == 1);\n    auto regions = decoder.DecodeBootControlRegions(v2_payload);\n    assert(regions.ok() && regions.value().size() == 1);\n    assert(regions.value()[0].hardware_id == "acme:boardx:soc-x1");\n    assert(regions.value()[0].profile_reference == "profile:boardx:v1");\n    assert(regions.value()[0].source_partition == "misc");\n    assert(regions.value()[0].byte_offset == 2048);\n    assert(regions.value()[0].byte_length == 32);\n    assert(!decoder.DecodeBootControlRegions(Authenticated(Payload())).ok());\n\n    auto malformed_v2 = Payload(2);\n    malformed_v2[malformed_v2.size() - 6] = 0;\n    assert(!decoder.Decode(Authenticated(malformed_v2)).ok());

    FakeTree tree;
    FakeBoot boot;
    SignedProfileBoundDeviceIdentityVerifier identity_verifier(
        tree, boot, Authenticated(Payload()));
    auto identity = identity_verifier.QueryVerifiedIdentity();
    assert(identity.ok());
    assert(identity.value().verified);
    assert(identity.value().codename == "boardx");

    auto truncated_bytes = Payload();
    truncated_bytes.pop_back();
    assert(!decoder.Decode(Authenticated(truncated_bytes)).ok());

    auto trailing_bytes = Payload();
    trailing_bytes.push_back(0);
    assert(!decoder.Decode(Authenticated(trailing_bytes)).ok());

    auto bad_version_bytes = Payload();
    bad_version_bytes[5] = 2;
    assert(!decoder.Decode(Authenticated(bad_version_bytes)).ok());

    auto bad_count_bytes = Payload();
    bad_count_bytes[7] = 0;
    assert(!decoder.Decode(Authenticated(bad_count_bytes)).ok());

    auto invalid_field_bytes = Payload();
    invalid_field_bytes[10] = 0;
    invalid_field_bytes[11] = 0;
    assert(!decoder.Decode(Authenticated(invalid_field_bytes)).ok());
    return 0;
}
