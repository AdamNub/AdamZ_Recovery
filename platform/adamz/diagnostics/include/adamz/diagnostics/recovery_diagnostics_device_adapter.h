#pragma once

#include "adamz/diagnostics/recovery_diagnostics_runtime.h"

#include <memory>
#include <string>

namespace adamz::diagnostics {

// Supplied only by a device adapter after profile trust, device identity,
// mount state, and destination safety have been checked. The universal
// diagnostics layer never discovers or mounts device partitions itself.
struct RecoveryDiagnosticsDeviceConfiguration {
    bool profile_verified{false};
    bool persistent_destination_mounted{false};
    std::string persistent_directory;
    bool pstore_available{false};
    std::string pstore_directory;
};

class IRecoveryDiagnosticsDeviceAdapter {
public:
    virtual ~IRecoveryDiagnosticsDeviceAdapter() = default;

    // Return false when the profile or its diagnostics capability is unknown,
    // untrusted, stale, or unavailable. Do not guess fallback paths.
    virtual bool GetRecoveryDiagnosticsConfiguration(
        RecoveryDiagnosticsDeviceConfiguration* configuration) const = 0;
};

// Creates a runtime only when a verified profile reports an already-mounted
// persistent destination. Pstore is optional; its source is never modified.
// The caller owns the returned runtime and must keep clock alive longer.
std::unique_ptr<RecoveryDiagnosticsRuntime> CreateRecoveryDiagnosticsRuntime(
    const IRecoveryDiagnosticsDeviceAdapter& adapter,
    const IBootDiagnosticsClock& clock,
    std::string boot_session_id);

}  // namespace adamz::diagnostics
