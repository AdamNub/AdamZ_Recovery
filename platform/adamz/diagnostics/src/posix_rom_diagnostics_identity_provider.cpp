#include "adamz/diagnostics/posix_rom_diagnostics_identity_provider.h"

#include <array>
#include <cctype>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace adamz::diagnostics {
namespace {
bool IsCanonicalBootUuid(const std::string& value) {
    if (value.size() != 36) return false;
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (value[i] != '-') return false;
        } else if (!((value[i] >= '0' && value[i] <= '9') ||
                     (value[i] >= 'a' && value[i] <= 'f') ||
                     (value[i] >= 'A' && value[i] <= 'F'))) {
            return false;
        }
    }
    return true;
}

bool ReadTrustedTextFile(const std::string& path, uid_t owner,
                         bool require_private, std::string* value) {
    if (path.empty() || value == nullptr) return false;
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st{};
    bool ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
              st.st_uid == owner && st.st_nlink == 1 && st.st_size > 0 &&
              st.st_size <= 128 && (st.st_mode & 0022) == 0;
    if (ok && require_private) ok = (st.st_mode & 0077) == 0;
    std::array<char, 129> buffer{};
    std::size_t used = 0;
    while (ok && used < static_cast<std::size_t>(st.st_size)) {
        const ssize_t count = read(fd, buffer.data() + used,
                                   static_cast<std::size_t>(st.st_size) - used);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { ok = false; break; }
        used += static_cast<std::size_t>(count);
    }
    if (close(fd) != 0) ok = false;
    if (!ok || used == 0) return false;
    std::string parsed(buffer.data(), used);
    while (!parsed.empty() && (parsed.back() == '\n' || parsed.back() == '\r'))
        parsed.pop_back();
    if (parsed.empty()) return false;
    for (unsigned char ch : parsed) {
        if (!(std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.'))
            return false;
    }
    *value = std::move(parsed);
    return true;
}
}  // namespace

PosixRomDiagnosticsIdentityProvider::PosixRomDiagnosticsIdentityProvider(
        std::string install_id_path, std::string boot_id_path,
        uid_t expected_install_owner_uid, uid_t expected_boot_owner_uid,
        const IRomDiagnosticsFingerprintProvider& fingerprint_provider)
    : install_id_path_(std::move(install_id_path)),
      boot_id_path_(std::move(boot_id_path)),
      expected_install_owner_uid_(expected_install_owner_uid),
      expected_boot_owner_uid_(expected_boot_owner_uid),
      fingerprint_provider_(fingerprint_provider) {}

bool PosixRomDiagnosticsIdentityProvider::ReadIdentity(
        RomDiagnosticsIdentity* identity) const {
    if (identity == nullptr) return false;
    RomDiagnosticsIdentity candidate;
    if (!ReadTrustedTextFile(install_id_path_, expected_install_owner_uid_, true,
                             &candidate.rom_install_id) ||
        !ReadTrustedTextFile(boot_id_path_, expected_boot_owner_uid_, false,
                             &candidate.boot_session_id) ||
        !IsCanonicalBootUuid(candidate.boot_session_id) ||
        !fingerprint_provider_.ReadFingerprint(&candidate.rom_fingerprint) ||
        candidate.rom_fingerprint.empty() ||
        candidate.rom_fingerprint.size() > 128)
        return false;
    *identity = std::move(candidate);
    return true;
}

}  // namespace adamz::diagnostics
