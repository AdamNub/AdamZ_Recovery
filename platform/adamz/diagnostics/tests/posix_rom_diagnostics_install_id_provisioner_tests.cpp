#include "adamz/diagnostics/posix_rom_diagnostics_install_id_provisioner.h"
#include <cassert>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
int main() {
    using adamz::diagnostics::PosixRomDiagnosticsInstallIdProvisioner;
    char path[] = "/tmp/adamz-install-id-XXXXXX";
    char* dir = mkdtemp(path); assert(dir != nullptr); assert(chmod(dir, 0700) == 0);
    std::string first;
    assert(PosixRomDiagnosticsInstallIdProvisioner::ProvisionNewInstall(
        dir, "adamz-diagnostics-install-id", getuid(), getuid(), getgid(), "", &first));
    assert(first.size() == 36 && first[8] == '-' && first[13] == '-' &&
           first[14] == '4' && first[18] == '-' && first[23] == '-');
    std::string rejected;
    assert(!PosixRomDiagnosticsInstallIdProvisioner::ProvisionNewInstall(
        dir, "adamz-diagnostics-install-id", getuid(), getuid(), getgid(), "", &rejected));
    assert(rejected.empty());
    std::string second;
    assert(!PosixRomDiagnosticsInstallIdProvisioner::ProvisionNewInstall(
        dir, "adamz-diagnostics-install-id", getuid(), getuid(), getgid(), "wrong", &second));
    assert(PosixRomDiagnosticsInstallIdProvisioner::ProvisionNewInstall(
        dir, "adamz-diagnostics-install-id", getuid(), getuid(), getgid(), first, &second));
    assert(second.size() == 36 && second != first);
    struct stat st{};
    const std::string target = std::string(dir) + "/adamz-diagnostics-install-id";
    assert(lstat(target.c_str(), &st) == 0 && S_ISREG(st.st_mode) &&
           st.st_uid == getuid() && st.st_gid == getgid() &&
           (st.st_mode & 0777) == 0600 && st.st_nlink == 1);
    const std::string link = std::string(dir) + "/identity-link";
    assert(symlink(target.c_str(), link.c_str()) == 0);
    assert(!PosixRomDiagnosticsInstallIdProvisioner::ProvisionNewInstall(
        dir, "identity-link", getuid(), getuid(), getgid(), second, &rejected));
    unlink(link.c_str()); unlink(target.c_str());
    unlink((std::string(dir) + "/.adamz-install-id.lock").c_str());
    assert(rmdir(dir) == 0);
    return 0;
}
