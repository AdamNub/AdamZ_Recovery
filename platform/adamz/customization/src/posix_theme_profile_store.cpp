#include "adamz/customization/posix_theme_profile_store.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace adamz::customization {
namespace {
constexpr std::size_t kMaxProfileBytes = 4096;

bool WriteAll(int fd, const char* data, std::size_t size) {
    while (size) {
        const ssize_t written = write(fd, data, size);
        if (written < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (written == 0) return false;
        data += written;
        size -= static_cast<std::size_t>(written);
    }
    return true;
}

bool ReadAll(int fd, std::string& out, std::size_t size) {
    out.clear();
    out.reserve(size);
    char buffer[512];
    while (out.size() < size) {
        const std::size_t wanted = std::min(sizeof(buffer), size - out.size());
        const ssize_t count = read(fd, buffer, wanted);
        if (count < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (count == 0) return false;
        out.append(buffer, static_cast<std::size_t>(count));
    }
    return true;
}

std::string Serialize(const ThemeProfile& p) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "ADAMZ_THEME_V1\n" << std::quoted(p.id) << '\n'
        << std::quoted(p.display_name) << '\n'
        << p.colors.background << ' ' << p.colors.surface << ' '
        << p.colors.elevated_surface << ' ' << p.colors.text_primary << ' '
        << p.colors.text_secondary << ' ' << p.colors.accent << ' '
        << p.colors.border << ' ' << p.colors.success << ' '
        << p.colors.warning << ' ' << p.colors.danger << '\n'
        << std::setprecision(9) << p.metrics.base_spacing << ' '
        << p.metrics.corner_radius << ' ' << p.metrics.control_height << ' '
        << p.metrics.body_text_size << ' ' << p.metrics.title_text_size << ' '
        << p.metrics.motion_scale << ' ' << p.metrics.reduce_motion << ' '
        << p.metrics.high_contrast << ' '
        << static_cast<int>(p.metrics.density) << '\n';
    return out.str();
}

bool Deserialize(const std::string& data, ThemeProfile& p) {
    std::istringstream in(data);
    in.imbue(std::locale::classic());
    std::string magic;
    int density = -1;
    if (!std::getline(in, magic) || magic != "ADAMZ_THEME_V1" ||
        !(in >> std::quoted(p.id) >> std::quoted(p.display_name) >>
          p.colors.background >> p.colors.surface >> p.colors.elevated_surface >>
          p.colors.text_primary >> p.colors.text_secondary >> p.colors.accent >>
          p.colors.border >> p.colors.success >> p.colors.warning >>
          p.colors.danger >> p.metrics.base_spacing >> p.metrics.corner_radius >>
          p.metrics.control_height >> p.metrics.body_text_size >>
          p.metrics.title_text_size >> p.metrics.motion_scale >>
          p.metrics.reduce_motion >> p.metrics.high_contrast >> density)) {
        return false;
    }
    in >> std::ws;
    if (!in.eof() || density < 0 || density > 2) return false;
    p.metrics.density = static_cast<Density>(density);
    return ValidateTheme(p).valid;
}

std::string ParentDirectory(const std::string& path) {
    const auto slash = path.find_last_of('/');
    if (slash == std::string::npos) return ".";
    if (slash == 0) return "/";
    return path.substr(0, slash);
}
}  // namespace

PosixThemeProfileStore::PosixThemeProfileStore(std::string path)
    : path_(std::move(path)) {}

bool PosixThemeProfileStore::Load(ThemeProfile& profile) {
    if (path_.empty()) return false;
    const int fd = open(path_.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st {};
    const bool safe = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
                      st.st_uid == geteuid() && st.st_nlink == 1 &&
                      (st.st_mode & (S_IRWXG | S_IRWXO)) == 0 && st.st_size > 0 &&
                      static_cast<std::uint64_t>(st.st_size) <= kMaxProfileBytes;
    std::string data;
    const bool read_ok = safe && ReadAll(fd, data, static_cast<std::size_t>(st.st_size));
    close(fd);
    if (!read_ok) return false;
    ThemeProfile candidate;
    if (!Deserialize(data, candidate)) return false;
    profile = std::move(candidate);
    return true;
}

bool PosixThemeProfileStore::Save(const ThemeProfile& profile) {
    if (path_.empty() || !ValidateTheme(profile).valid) return false;
    const std::string data = Serialize(profile);
    if (data.empty() || data.size() > kMaxProfileBytes) return false;

    std::string temp = path_ + ".tmp.XXXXXX";
    std::vector<char> temp_path(temp.begin(), temp.end());
    temp_path.push_back('\0');
    const int fd = mkstemp(temp_path.data());
    if (fd < 0) return false;
    const std::string actual_temp(temp_path.data());
    const int flags = fcntl(fd, F_GETFD);
    const bool cloexec_ok = flags >= 0 && fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == 0;
    const bool ok = cloexec_ok && fchmod(fd, S_IRUSR | S_IWUSR) == 0 &&
                    WriteAll(fd, data.data(), data.size()) && fsync(fd) == 0;
    const bool close_ok = close(fd) == 0;
    bool committed = ok && close_ok && rename(actual_temp.c_str(), path_.c_str()) == 0;
    if (committed) {
        const int dir_fd = open(ParentDirectory(path_).c_str(),
                                O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
        committed = dir_fd >= 0 && fsync(dir_fd) == 0;
        if (dir_fd >= 0) close(dir_fd);
    }
    if (!committed) unlink(actual_temp.c_str());
    return committed;
}

const std::string& PosixThemeProfileStore::Path() const noexcept { return path_; }

}  // namespace adamz::customization
