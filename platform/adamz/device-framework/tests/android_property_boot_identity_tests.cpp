#include <cassert>
#include <map>
#include <string>

#include "adamz/device/device_identity_verifier.h"

namespace {

class FakePropertyReader final : public adamz::device::IAndroidSystemPropertyReader {
public:
    adamz::core::Result<std::string> ReadProperty(const std::string& name) override {
        const auto found = values.find(name);
        if (found == values.end()) {
            return adamz::core::Result<std::string>::Failure(
                {adamz::core::ErrorCode::kPreconditionFailed,
                 "property missing", "fake-properties", false, false});
        }
        return adamz::core::Result<std::string>::Success(found->second);
    }
    std::map<std::string, std::string> values{
        {"ro.product.manufacturer", "Acme"},
        {"ro.product.model", "Example Phone"},
        {"ro.product.device", "boardx"},
        {"ro.hardware", "soc-x1"},
    };
};

}  // namespace

int main() {
    using namespace adamz;
    FakePropertyReader reader;
    device::AndroidPropertyBootIdentitySource source(reader);

    auto evidence = source.ReadBootIdentityEvidence();
    assert(evidence.ok());
    assert(evidence.value().manufacturer == "Acme");
    assert(evidence.value().product == "Example Phone");
    assert(evidence.value().device == "boardx");
    assert(evidence.value().hardware == "soc-x1");
    assert(!evidence.value().evidence_reference.empty());

    reader.values.erase("ro.hardware");
    assert(!source.ReadBootIdentityEvidence().ok());
    reader.values["ro.hardware"] = "";
    assert(!source.ReadBootIdentityEvidence().ok());
    reader.values["ro.hardware"] = std::string("bad\nvalue");
    assert(!source.ReadBootIdentityEvidence().ok());
    reader.values["ro.hardware"] = std::string(257, 'x');
    assert(!source.ReadBootIdentityEvidence().ok());

    return 0;
}
