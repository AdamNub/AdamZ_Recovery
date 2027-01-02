#include "adamz/diagnostics/recovery_diagnostics_device_adapter.h"
#include <utility>
namespace adamz::diagnostics {
namespace {
bool IsSafeAbsoluteDirectory(const std::string& path) {
    if (path.size() < 2 || path.front() != '/' || path.back() == '/') return false;
    std::size_t start = 1;
    while (start < path.size()) {
        const std::size_t end = path.find('/', start);
        const std::size_t length = (end == std::string::npos ? path.size() : end) - start;
        if (length == 0) return false;
        const std::string component = path.substr(start, length);
        if (component == "." || component == "..") return false;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return true;
}
}
std::unique_ptr<RecoveryDiagnosticsRuntime> CreateRecoveryDiagnosticsRuntime(
        const IRecoveryDiagnosticsDeviceAdapter& adapter,
        const IBootDiagnosticsClock& clock, std::string boot_session_id) {
    RecoveryDiagnosticsDeviceConfiguration configuration;
    if (!adapter.GetRecoveryDiagnosticsConfiguration(&configuration) ||
        !configuration.profile_verified || !configuration.persistent_destination_mounted ||
        !IsSafeAbsoluteDirectory(configuration.persistent_directory)) return nullptr;
    std::string pstore_directory;
    if (configuration.pstore_available) {
        if (!IsSafeAbsoluteDirectory(configuration.pstore_directory)) return nullptr;
        pstore_directory = std::move(configuration.pstore_directory);
    }
    std::string rom_spool_directory;
    if (configuration.rom_spool_mounted) {
        if (!IsSafeAbsoluteDirectory(configuration.rom_spool_directory)) return nullptr;
        rom_spool_directory = std::move(configuration.rom_spool_directory);
    } else if (!configuration.rom_spool_directory.empty()) return nullptr;
    return std::make_unique<RecoveryDiagnosticsRuntime>(
        std::move(configuration.persistent_directory), std::move(pstore_directory),
        clock, std::move(boot_session_id), std::move(rom_spool_directory),
        configuration.rom_spool_owner_uid);
}
}  // namespace adamz::diagnostics
