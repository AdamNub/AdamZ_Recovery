#include "adamz/ui/linux_hardware_probe.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <dirent.h>
#include <fcntl.h>
#include <limits>
#include <sstream>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace adamz::ui {
namespace {

constexpr std::size_t kMaxSysfsFileBytes = 256;
constexpr std::size_t kMaxMeminfoBytes = 64 * 1024;
constexpr std::size_t kMaxPowerSupplyEntries = 32;

std::string Trim(std::string value) {
    while (!value.empty() &&
           (value.back() == '\n' || value.back() == '\r' ||
            value.back() == ' ' || value.back() == '\t')) {
        value.pop_back();
    }
    std::size_t start = 0;
    while (start < value.size() &&
           (value[start] == ' ' || value[start] == '\t')) {
        ++start;
    }
    return value.substr(start);
}

std::string ToLowerAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

std::optional<std::string> ReadBoundedFile(const std::string& path, std::size_t max_bytes) {
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return std::nullopt;
    struct stat st {};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        return std::nullopt;
    }
    std::string out;
    char buf[512];
    while (out.size() <= max_bytes) {
        const std::size_t chunk = std::min(sizeof(buf), (max_bytes + 1) - out.size());
        const ssize_t n = read(fd, buf, chunk);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return std::nullopt;
        }
        if (n == 0) break;
        out.append(buf, static_cast<std::size_t>(n));
    }
    close(fd);
    if (out.empty() || out.size() > max_bytes) return std::nullopt;
    return out;
}

std::optional<std::string> ReadBoundedFileAt(int dir_fd, const char* name, std::size_t max_bytes) {
    if (dir_fd < 0 || !name || name[0] == '\0') return std::nullopt;
    const int fd = openat(dir_fd, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return std::nullopt;

    struct stat st {};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        return std::nullopt;
    }

    std::string out;
    char buf[512];
    while (out.size() <= max_bytes) {
        const std::size_t chunk = std::min(sizeof(buf), (max_bytes + 1) - out.size());
        const ssize_t n = read(fd, buf, chunk);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return std::nullopt;
        }
        if (n == 0) break;
        out.append(buf, static_cast<std::size_t>(n));
    }
    close(fd);
    if (out.empty() || out.size() > max_bytes) return std::nullopt;
    return out;
}

std::optional<std::int64_t> ParseStrictInt64(const std::string& raw) {
    const std::string s = Trim(raw);
    if (s.empty()) return std::nullopt;
    std::size_t pos = 0;
    bool negative = false;
    if (s[0] == '-') {
        if (s.size() == 1) return std::nullopt;
        negative = true;
        pos = 1;
    }
    std::uint64_t acc = 0;
    for (; pos < s.size(); ++pos) {
        if (!std::isdigit(static_cast<unsigned char>(s[pos]))) return std::nullopt;
        const std::uint64_t digit = static_cast<std::uint64_t>(s[pos] - '0');
        if (acc > (static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) - digit) / 10) {
            return std::nullopt;
        }
        acc = acc * 10 + digit;
    }
    const std::int64_t val = static_cast<std::int64_t>(acc);
    return negative ? -val : val;
}

BatteryHealth ParseBatteryHealth(const std::string& raw) {
    const std::string lower = ToLowerAscii(Trim(raw));
    if (lower == "good") return BatteryHealth::kGood;
    if (lower == "overheat") return BatteryHealth::kOverheat;
    if (lower == "dead") return BatteryHealth::kDead;
    if (lower == "over voltage") return BatteryHealth::kOverVoltage;
    if (lower == "cold") return BatteryHealth::kCold;
    return BatteryHealth::kUnknown;
}

bool GetTrustedPowerSupplyClassTarget(int root_fd, const char* name, std::string* target_out) {
    if (target_out == nullptr) return false;
    char target[4096];
    const ssize_t length = readlinkat(root_fd, name, target, sizeof(target) - 1);
    if (length <= 0 || static_cast<std::size_t>(length) >= sizeof(target) - 1) return false;
    const std::string resolved(target, static_cast<std::size_t>(length));
    constexpr const char* kTrustedPrefix = "../../devices/";
    const std::size_t prefix_size = std::char_traits<char>::length(kTrustedPrefix);
    if (resolved.compare(0, prefix_size, kTrustedPrefix) != 0) return false;
    std::size_t start = prefix_size;
    while (start < resolved.size()) {
        const std::size_t end = resolved.find('/', start);
        const std::string component = resolved.substr(
            start, end == std::string::npos ? std::string::npos : end - start);
        if (component.empty() || component == "." || component == "..") return false;
        for (unsigned char c : component) {
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == ':')) return false;
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    *target_out = resolved;
    return true;
}

bool IsSafeEntryName(const char* name) {
    if (!name || name[0] == '\0' || name[0] == '.') return false;
    for (const char* p = name; *p != '\0'; ++p) {
        const unsigned char c = static_cast<unsigned char>(*p);
        if (c == '/' || c == '\\' || c < 0x20 || c == 0x7f) return false;
    }
    return true;
}

std::optional<std::uint64_t> ParseMeminfoKiBLine(const std::string& line,
                                                 const std::string& key) {
    if (line.compare(0, key.size(), key) != 0) return std::nullopt;
    std::istringstream in(line.substr(key.size()));
    std::uint64_t kib = 0;
    std::string unit;
    if (!(in >> kib >> unit) || unit != "kB") return std::nullopt;
    if (kib > std::numeric_limits<std::uint64_t>::max() / 1024ULL) return std::nullopt;
    return kib * 1024ULL;
}

}  // namespace

std::optional<BatterySnapshot> ReadLinuxBatterySnapshot(const std::string& power_supply_dir) {
    if (power_supply_dir.empty()) return std::nullopt;
    const int root_fd = open(power_supply_dir.c_str(),
                             O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
    if (root_fd < 0) return std::nullopt;
    const int scan_fd = dup(root_fd);
    if (scan_fd < 0) {
        close(root_fd);
        return std::nullopt;
    }
    DIR* dir = fdopendir(scan_fd);
    if (!dir) {
        close(scan_fd);
        close(root_fd);
        return std::nullopt;
    }

    std::optional<BatterySnapshot> found;
    std::size_t scanned = 0;
    while (struct dirent* entry = readdir(dir)) {
        if (++scanned > kMaxPowerSupplyEntries) break;
        if (!IsSafeEntryName(entry->d_name)) continue;
        struct stat entry_stat {};
        if (fstatat(root_fd, entry->d_name, &entry_stat, AT_SYMLINK_NOFOLLOW) != 0) continue;
        int battery_fd = -1;
        if (S_ISDIR(entry_stat.st_mode)) {
            battery_fd = openat(root_fd, entry->d_name,
                                O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
        } else if (S_ISLNK(entry_stat.st_mode)) {
            std::string trusted_target;
            if (GetTrustedPowerSupplyClassTarget(root_fd, entry->d_name, &trusted_target)) {
                // Open the validated target itself rather than re-following the
                // class symlink, avoiding a link-target swap between validation
                // and open. Standard class links resolve into /sys/devices.
                battery_fd = openat(root_fd, trusted_target.c_str(),
                                    O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
            }
        }
        if (battery_fd < 0) continue;
        struct stat battery_stat {};
        if (fstat(battery_fd, &battery_stat) != 0 || !S_ISDIR(battery_stat.st_mode)) {
            close(battery_fd);
            continue;
        }

        const auto type = ReadBoundedFileAt(battery_fd, "type", kMaxSysfsFileBytes);
        if (!type.has_value() || ToLowerAscii(Trim(*type)) != "battery") {
            close(battery_fd);
            continue;
        }

        BatterySnapshot bat;
        bat.present = true;
        if (const auto present = ReadBoundedFileAt(battery_fd, "present", kMaxSysfsFileBytes)) {
            if (const auto val = ParseStrictInt64(*present)) bat.present = (*val != 0);
        }
        if (const auto cap = ReadBoundedFileAt(battery_fd, "capacity", kMaxSysfsFileBytes)) {
            if (const auto val = ParseStrictInt64(*cap)) {
                if (*val >= 0 && *val <= 100) bat.percent = static_cast<int>(*val);
            }
        }
        if (const auto status = ReadBoundedFileAt(battery_fd, "status", kMaxSysfsFileBytes)) {
            const std::string value = ToLowerAscii(Trim(*status));
            bat.charging = (value == "charging" || value == "full");
        }
        if (const auto temp = ReadBoundedFileAt(battery_fd, "temp", kMaxSysfsFileBytes)) {
            if (const auto val = ParseStrictInt64(*temp)) {
                if (*val >= -500 && *val <= 1200) {
                    bat.temperature_tenths_c = static_cast<int>(*val);
                    bat.temperature_known = true;
                }
            }
        }
        if (const auto volt = ReadBoundedFileAt(battery_fd, "voltage_now", kMaxSysfsFileBytes)) {
            if (const auto val = ParseStrictInt64(*volt)) {
                if (*val > 0 && *val <= 20000000) {
                    bat.voltage_mv = static_cast<std::uint32_t>(*val / 1000);
                }
            }
        }
        if (const auto health = ReadBoundedFileAt(battery_fd, "health", kMaxSysfsFileBytes)) {
            bat.health = ParseBatteryHealth(*health);
        }
        close(battery_fd);
        found = bat;
        break;
    }

    closedir(dir);
    close(root_fd);
    return found;
}

std::optional<MemorySnapshot> ReadLinuxMemorySnapshot(const std::string& meminfo_path) {
    if (meminfo_path.empty()) return std::nullopt;
    const auto text = ReadBoundedFile(meminfo_path, kMaxMeminfoBytes);
    if (!text.has_value()) return std::nullopt;

    std::optional<std::uint64_t> total;
    std::optional<std::uint64_t> available;
    std::optional<std::uint64_t> mem_free;

    std::istringstream in(*text);
    std::string line;
    while (std::getline(in, line)) {
        if (!total.has_value()) {
            total = ParseMeminfoKiBLine(line, "MemTotal:");
        }
        if (!available.has_value()) {
            available = ParseMeminfoKiBLine(line, "MemAvailable:");
        }
        if (!mem_free.has_value()) {
            mem_free = ParseMeminfoKiBLine(line, "MemFree:");
        }
    }

    const auto chosen_avail = available.has_value() ? available : mem_free;
    if (!total.has_value() || *total == 0 || !chosen_avail.has_value() ||
        *chosen_avail > *total) {
        return std::nullopt;
    }
    return MemorySnapshot{*total, *chosen_avail};
}

std::optional<StorageSummarySnapshot> ReadPosixStorageSummary(const std::string& mount_path) {
    if (mount_path.empty()) return std::nullopt;
    struct statvfs vfs {};
    if (statvfs(mount_path.c_str(), &vfs) != 0) return std::nullopt;

    const std::uint64_t block_size =
        vfs.f_frsize > 0 ? static_cast<std::uint64_t>(vfs.f_frsize)
                         : static_cast<std::uint64_t>(vfs.f_bsize);
    if (block_size == 0 || vfs.f_blocks == 0) return std::nullopt;

    const std::uint64_t blocks = static_cast<std::uint64_t>(vfs.f_blocks);
    const std::uint64_t avail_blocks = static_cast<std::uint64_t>(vfs.f_bavail);
    if (avail_blocks > blocks) return std::nullopt;
    if (blocks > std::numeric_limits<std::uint64_t>::max() / block_size) return std::nullopt;

    return StorageSummarySnapshot{blocks * block_size, avail_blocks * block_size};
}

}  // namespace adamz::ui
