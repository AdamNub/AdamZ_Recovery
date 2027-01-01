#include "adamz/diagnostics/posix_rom_diagnostics_identity_provider.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {
class Fingerprint final
    : public adamz::diagnostics::IRomDiagnosticsFingerprintProvider {
public:
    bool ReadFingerprint(std::string* out) const override {
        if (out == nullptr) return false;
        *out = "generic/device:15/BUILD/userdebug";
        return true;
    }
};
void Write(const std::string& path, const std::string& value, mode_t mode) {
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, mode);
    assert(fd >= 0);
    assert(write(fd, value.data(), value.size()) ==
           static_cast<ssize_t>(value.size()));
    assert(fchmod(fd, mode) == 0);
    assert(close(fd) == 0);
}
}  // namespace

int main() {
    using namespace adamz::diagnostics;
    char dir_template[] = "/tmp/adamz-identity-XXXXXX";
    char* dir = mkdtemp(dir_template);
    assert(dir != nullptr);
    assert(chmod(dir, 0700) == 0);
    const std::string install = std::string(dir) + "/install-id";
    const std::string boot = std::string(dir) + "/boot-id";
    Write(install, "trusted-install-001\n", 0600);
    Write(boot, "12345678-1234-1234-1234-123456789abc\n", 0644);

    Fingerprint fingerprint;
    PosixRomDiagnosticsIdentityProvider provider(install, boot, getuid(), getuid(),
                                                  fingerprint);
    RomDiagnosticsIdentity identity;
    assert(provider.ReadIdentity(&identity));
    assert(identity.rom_install_id == "trusted-install-001");
    assert(identity.boot_session_id == "12345678-1234-1234-1234-123456789abc");
    assert(identity.rom_fingerprint == "generic/device:15/BUILD/userdebug");

    // The install identity must be private and a single regular file.
    assert(chmod(install.c_str(), 0644) == 0);
    assert(!provider.ReadIdentity(&identity));
    assert(chmod(install.c_str(), 0600) == 0);

    // Reject malformed identifiers and never partially overwrite the output.
    Write(boot, "../not-a-boot-id\n", 0644);
    identity.boot_session_id = "sentinel";
    assert(!provider.ReadIdentity(&identity));
    assert(identity.boot_session_id == "sentinel");

    // A boot ID must be a canonical 36-character UUID, not merely a safe path
    // component. Reject short, long and incorrectly punctuated values.
    Write(boot, "not-a-uuid\\n", 0644);
    assert(!provider.ReadIdentity(&identity));
    Write(boot, "12345678-1234-1234-1234-123456789abz\\n", 0644);
    assert(!provider.ReadIdentity(&identity));
    Write(boot, "123456781234-1234-1234-123456789abc\\n", 0644);
    assert(!provider.ReadIdentity(&identity));
    Write(boot, "12345678-1234-1234-1234-123456789abc\\n", 0644);
    assert(provider.ReadIdentity(&identity));

    // Symlink substitution must fail because every input is opened no-follow.
    const std::string link = std::string(dir) + "/install-link";
    assert(symlink(install.c_str(), link.c_str()) == 0);
    PosixRomDiagnosticsIdentityProvider symlink_provider(link, boot, getuid(), getuid(),
                                                          fingerprint);
    assert(!symlink_provider.ReadIdentity(&identity));

    unlink(link.c_str());
    unlink(install.c_str());
    unlink(boot.c_str());
    assert(rmdir(dir) == 0);
    return 0;
}
