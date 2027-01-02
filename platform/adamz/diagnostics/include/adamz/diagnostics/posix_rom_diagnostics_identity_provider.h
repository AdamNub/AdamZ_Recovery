#pragma once

#include "adamz/diagnostics/rom_diagnostics_agent.h"

#include <sys/types.h>
#include <string>

namespace adamz::diagnostics {

// The fingerprint is supplied by a platform adapter (for Android, a
// read-only system-property adapter). This keeps Android property APIs out
// of the universal diagnostics core.
class IRomDiagnosticsFingerprintProvider {
public:
    virtual ~IRomDiagnosticsFingerprintProvider() = default;
    virtual bool ReadFingerprint(std::string* fingerprint) const = 0;
};

// Reads an install ID from a caller-selected trusted file and the current
// Linux boot UUID from a caller-selected kernel interface. Paths are supplied
// by a verified platform adapter; this class never discovers or mounts them.
// The install-ID file must have been provisioned by a trusted installer.
class PosixRomDiagnosticsIdentityProvider final
    : public IRomDiagnosticsIdentityProvider {
public:
    PosixRomDiagnosticsIdentityProvider(
        std::string install_id_path, std::string boot_id_path,
        uid_t expected_install_owner_uid, uid_t expected_boot_owner_uid,
        const IRomDiagnosticsFingerprintProvider& fingerprint_provider);

    bool ReadIdentity(RomDiagnosticsIdentity* identity) const override;

private:
    std::string install_id_path_;
    std::string boot_id_path_;
    uid_t expected_install_owner_uid_;
    uid_t expected_boot_owner_uid_;
    const IRomDiagnosticsFingerprintProvider& fingerprint_provider_;
};

}  // namespace adamz::diagnostics
