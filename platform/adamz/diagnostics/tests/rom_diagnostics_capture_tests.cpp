#include "adamz/diagnostics/rom_diagnostics_capture.h"
#include <cassert>
#include <string>
#include <vector>
int main() {
    using namespace adamz::diagnostics;
    const std::vector<std::uint8_t> bytes{'a','b','c'};
    std::vector<std::uint8_t> payload;
    assert(BuildFileCapturePayload("tombstone_01", 1234, 3, bytes, 128, &payload));
    assert(std::string(payload.begin(), payload.end()) == "file=tombstone_01;mtime=1234;size=3\nabc");
    assert(!BuildFileCapturePayload("../secret", 1234, 3, bytes, 128, &payload) && payload.empty());
    assert(!BuildFileCapturePayload("tombstone_01", -1, 3, bytes, 128, &payload));
    assert(!BuildFileCapturePayload("tombstone_01", 1234, 4, bytes, 128, &payload));
    assert(!BuildFileCapturePayload("tombstone_01", 1234, 3, bytes, 8, &payload));
    const std::string logs =
        "I init: Service 'vendor.foo' exited with status 1\n"
        "I unrelated: normal startup\n"
        "E servicemanager: service camera died\n"
        "E app: unrelated failure\n";
    std::vector<std::uint8_t> failures;
    assert(ExtractServiceFailureLines(logs, 256, &failures));
    const std::string extracted(failures.begin(), failures.end());
    assert(extracted.find("vendor.foo") != std::string::npos);
    assert(extracted.find("service camera died") != std::string::npos);
    assert(extracted.find("normal startup") == std::string::npos);
    assert(ExtractServiceFailureLines(logs, 8, &failures) && failures.size() <= 8);
    assert(ExtractServiceFailureLines("ordinary log only\n", 64, &failures) && failures.empty());
    return 0;
}
