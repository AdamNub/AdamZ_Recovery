#pragma once
#include <sys/types.h>
#include <string>
namespace adamz::diagnostics {
// Trusted installer primitive. Call only after a successful ROM install.
// Existing identity is replaced only when the exact prior ID is supplied.
class PosixRomDiagnosticsInstallIdProvisioner final {
public:
    static bool ProvisionNewInstall(const std::string& directory,
        const std::string& filename, uid_t expected_directory_owner,
        uid_t file_owner, gid_t file_group,
        const std::string& expected_previous_id, std::string* new_install_id);
};
}  // namespace adamz::diagnostics
