#include <cassert>
#include <cstdint>
#include <vector>

#include "adamz/device/signed_profile_payload_decoder.h"

namespace {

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
std::vector<std::uint8_t> Payload() {
    std::vector<std::uint8_t> out{'A','Z','P','F',0,1,0,1};
    const char* fields[] = {
        "vendor,board-x", "Example Phone", "Acme", "Example Phone",
        "boardx", "soc-x1", "Acme", "Example Phone", "boardx",
        "acme:boardx:soc-x1", "profile:boardx:v1"
    };
    for (const char* field : fields) Field(&out, field);
    return out;
}

}  // namespace

int main() {
    using namespace adamz::device;
    SignedDeviceProfilePayloadDecoder decoder;
    VerifiedDeviceProfilePayload payload_for_test("test-key", Payload());
    auto decoded = decoder.Decode(payload_for_test);
    assert(decoded.ok());
    assert(decoded.value().size() == 1);
    assert(decoded.value()[0].codename == "boardx");
    assert(decoded.value()[0].hardware_id == "acme:boardx:soc-x1");

    auto truncated_bytes = Payload();
    truncated_bytes.pop_back();
    VerifiedDeviceProfilePayload truncated("test-key", truncated_bytes);
    assert(!decoder.Decode(truncated).ok());

    auto trailing_bytes = Payload();
    trailing_bytes.push_back(0);
    VerifiedDeviceProfilePayload trailing("test-key", trailing_bytes);
    assert(!decoder.Decode(trailing).ok());

    auto bad_version_bytes = Payload();
    bad_version_bytes[5] = 2;
    VerifiedDeviceProfilePayload bad_version("test-key", bad_version_bytes);
    assert(!decoder.Decode(bad_version).ok());

    auto bad_count_bytes = Payload();
    bad_count_bytes[7] = 0;
    VerifiedDeviceProfilePayload bad_count("test-key", bad_count_bytes);
    assert(!decoder.Decode(bad_count).ok());

    auto invalid_field_bytes = Payload();
    invalid_field_bytes[10] = 0;
    invalid_field_bytes[11] = 0;
    VerifiedDeviceProfilePayload invalid_field("test-key", invalid_field_bytes);
    assert(!decoder.Decode(invalid_field).ok());
    return 0;
}
