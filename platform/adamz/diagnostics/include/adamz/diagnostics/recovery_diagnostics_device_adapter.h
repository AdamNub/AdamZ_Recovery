#pragma once
#include "adamz/diagnostics/recovery_diagnostics_runtime.h"
#include <memory>
#include <string>
#include <sys/types.h>
namespace adamz::diagnostics {
struct RecoveryDiagnosticsDeviceConfiguration {
    bool profile_verified{false};
    bool persistent_destination_mounted{false};
    std::string persistent_directory;
    bool pstore_available{false};
    std::string pstore_directory;
    // Optional already-mounted ROM spool, verified by the trusted profile adapter.
    bool rom_spool_mounted{false};
    std::string rom_spool_directory;
    uid_t rom_spool_owner_uid{0};
};
class IRecoveryDiagnosticsDeviceAdapter {
public:
    virtual ~IRecoveryDiagnosticsDeviceAdapter() = default;
    virtual bool GetRecoveryDiagnosticsConfiguration(
        RecoveryDiagnosticsDeviceConfiguration* configuration) const = 0;
};
std::unique_ptr<RecoveryDiagnosticsRuntime> CreateRecoveryDiagnosticsRuntime(
    const IRecoveryDiagnosticsDeviceAdapter& adapter,
    const IBootDiagnosticsClock& clock, std::string boot_session_id);
}  // namespace adamz::diagnostics
