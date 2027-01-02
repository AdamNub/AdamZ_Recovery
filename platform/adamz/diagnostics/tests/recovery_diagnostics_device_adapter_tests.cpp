#include "adamz/diagnostics/recovery_diagnostics_device_adapter.h"
#include <cassert>
#include <string>
namespace {
class Clock final : public adamz::diagnostics::IBootDiagnosticsClock {
public:
    std::uint64_t NowUnixSeconds() const override { return 1700005678; }
};
class Adapter final : public adamz::diagnostics::IRecoveryDiagnosticsDeviceAdapter {
public:
    adamz::diagnostics::RecoveryDiagnosticsDeviceConfiguration configuration;
    bool responds{true};
    bool GetRecoveryDiagnosticsConfiguration(
            adamz::diagnostics::RecoveryDiagnosticsDeviceConfiguration* output) const override {
        if (!responds || output == nullptr) return false;
        *output = configuration;
        return true;
    }
};
}
int main() {
    using namespace adamz::diagnostics;
    Clock clock;
    Adapter adapter;
    adapter.configuration.profile_verified = true;
    adapter.configuration.persistent_destination_mounted = true;
    adapter.configuration.persistent_directory = "/tmp/adamz-diagnostics";
    adapter.configuration.pstore_available = false;
    adapter.configuration.pstore_directory = "../not-a-pstore-path";
    assert(CreateRecoveryDiagnosticsRuntime(adapter, clock, "adapter-test-session") != nullptr);
    adapter.configuration.profile_verified = false;
    assert(CreateRecoveryDiagnosticsRuntime(adapter, clock, "untrusted-profile") == nullptr);
    adapter.configuration.profile_verified = true;
    adapter.configuration.persistent_destination_mounted = false;
    assert(CreateRecoveryDiagnosticsRuntime(adapter, clock, "unmounted-destination") == nullptr);
    adapter.configuration.persistent_destination_mounted = true;
    adapter.configuration.persistent_directory = "relative/path";
    assert(CreateRecoveryDiagnosticsRuntime(adapter, clock, "relative-path") == nullptr);
    adapter.configuration.persistent_directory = "/tmp/../data";
    assert(CreateRecoveryDiagnosticsRuntime(adapter, clock, "traversal-path") == nullptr);
    adapter.configuration.persistent_directory = "/tmp/adamz-diagnostics";
    adapter.configuration.pstore_available = true;
    adapter.configuration.pstore_directory = "/sys/fs/pstore/../other";
    assert(CreateRecoveryDiagnosticsRuntime(adapter, clock, "unsafe-pstore-path") == nullptr);
    adapter.configuration.pstore_available = false;
    adapter.configuration.rom_spool_mounted = true;
    adapter.configuration.rom_spool_directory = "relative/spool";
    assert(CreateRecoveryDiagnosticsRuntime(adapter, clock, "unsafe-rom-spool") == nullptr);
    adapter.configuration.rom_spool_directory = "/data/adamz-spool";
    assert(CreateRecoveryDiagnosticsRuntime(adapter, clock, "valid-rom-spool") != nullptr);
    adapter.configuration.rom_spool_mounted = false;
    adapter.responds = false;
    assert(CreateRecoveryDiagnosticsRuntime(adapter, clock, "adapter-unavailable") == nullptr);
    return 0;
}
