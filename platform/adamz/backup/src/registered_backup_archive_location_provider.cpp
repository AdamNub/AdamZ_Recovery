#include "adamz/backup/registered_backup_archive_location_provider.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace adamz::backup {
namespace {

constexpr char kDestinationPrefix[] = "adb-dest-v1/";
constexpr char kBackupPrefix[] = "adb-backup-v1/";
constexpr char kHex[] = "0123456789abcdef";

core::Error Invalid(const char* message) {
    return {core::ErrorCode::kInvalidArgument, message,
            "registered-backup-location-provider", false, false};
}
core::Error Missing() {
    return {core::ErrorCode::kTargetNotFound,
            "The opaque backup storage location is not registered.",
            "registered-backup-location-provider", false, false};
}
core::Error IoFailure(const char* message) {
    return {core::ErrorCode::kIoFailure, message,
            "registered-backup-location-provider", true, false};
}

bool HasControl(const std::string& value) {
    for (unsigned char c : value) {
        if (c < 0x20 || c == 0x7f) return true;
    }
    return false;
}

int HexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

}  // namespace

bool RegisteredBackupArchiveLocationProvider::ValidLocation(
    const storage::StorageLocation& location) {
    return !location.provider_id.empty() &&
           location.provider_id.size() <= 128 &&
           !location.opaque_location_id.empty() &&
           location.opaque_location_id.size() <= 256 &&
           !HasControl(location.provider_id) &&
           !HasControl(location.opaque_location_id);
}

bool RegisteredBackupArchiveLocationProvider::ValidArchiveDirectoryName(
    const std::string& name) {
    if (name.empty() || name.size() > 128 || name == "." || name == "..") {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '-' || c == '_';
    });
}

std::string RegisteredBackupArchiveLocationProvider::EncodeHex(
    const std::string& value) {
    std::string encoded;
    encoded.reserve(value.size() * 2);
    for (unsigned char c : value) {
        encoded.push_back(kHex[c >> 4]);
        encoded.push_back(kHex[c & 0x0f]);
    }
    return encoded;
}

bool RegisteredBackupArchiveLocationProvider::DecodeHex(
    const std::string& value, std::string* decoded) {
    if (!decoded || value.empty() || value.size() % 2 != 0 ||
        value.size() > 512) return false;
    std::string result;
    result.reserve(value.size() / 2);
    for (std::size_t i = 0; i < value.size(); i += 2) {
        const int high = HexValue(value[i]);
        const int low = HexValue(value[i + 1]);
        if (high < 0 || low < 0) return false;
        const char c = static_cast<char>((high << 4) | low);
        if (c == '\0' || static_cast<unsigned char>(c) < 0x20 ||
            static_cast<unsigned char>(c) == 0x7f) return false;
        result.push_back(c);
    }
    *decoded = std::move(result);
    return true;
}

core::Result<RegisteredBackupArchiveLocationProvider::ParsedReference>
RegisteredBackupArchiveLocationProvider::ParseReference(
    const std::string& reference, bool require_backup) {
    if (reference.empty() || reference.size() > 1024) {
        return core::Result<ParsedReference>::Failure(
            Invalid("Opaque archive reference is empty or exceeds its limit."));
    }
    const bool is_backup = reference.compare(0, sizeof(kBackupPrefix) - 1,
                                             kBackupPrefix) == 0;
    const bool is_destination = reference.compare(
        0, sizeof(kDestinationPrefix) - 1, kDestinationPrefix) == 0;
    if ((require_backup && !is_backup) || (!require_backup && !is_destination)) {
        return core::Result<ParsedReference>::Failure(
            Invalid("Opaque archive reference has an unexpected version or type."));
    }

    const std::string prefix = is_backup ? kBackupPrefix : kDestinationPrefix;
    std::vector<std::string> fields;
    std::size_t start = prefix.size();
    while (start <= reference.size()) {
        const auto end = reference.find('/', start);
        fields.push_back(reference.substr(
            start, end == std::string::npos ? std::string::npos : end - start));
        if (end == std::string::npos) break;
        start = end + 1;
    }
    if (fields.size() != (is_backup ? 4U : 3U)) {
        return core::Result<ParsedReference>::Failure(
            Invalid("Opaque archive reference has an invalid field count."));
    }

    ParsedReference parsed;
    parsed.backup = is_backup;
    if (!DecodeHex(fields[0], &parsed.location.provider_id) ||
        !DecodeHex(fields[1], &parsed.location.opaque_location_id) ||
        !ValidLocation(parsed.location) ||
        fields[2].empty() || fields[2].size() > 20 ||
        !std::all_of(fields[2].begin(), fields[2].end(), [](unsigned char c) {
            return c >= '0' && c <= '9';
        })) {
        return core::Result<ParsedReference>::Failure(
            Invalid("Opaque archive reference contains an invalid storage location."));
    }
    std::uint64_t generation = 0;
    for (unsigned char c : fields[2]) {
        const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
        if (generation > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) {
            return core::Result<ParsedReference>::Failure(
                Invalid("Mount generation overflows."));
        }
        generation = generation * 10 + digit;
    }
    if (generation == 0 || (fields[2].size() > 1 && fields[2][0] == '0')) {
        return core::Result<ParsedReference>::Failure(
            Invalid("Mount generation is invalid."));
    }
    parsed.mount_generation = generation;
    if (is_backup) {
        if (!ValidArchiveDirectoryName(fields[3])) {
            return core::Result<ParsedReference>::Failure(
                Invalid("Backup directory identifier is invalid."));
        }
        parsed.archive_directory_name = fields[3];
    }
    return core::Result<ParsedReference>::Success(std::move(parsed));
}

core::Result<std::string>
RegisteredBackupArchiveLocationProvider::MakeDestinationReference(
    const storage::StorageLocation& location,
    std::uint64_t mount_generation) const {
    if (!ValidLocation(location) || mount_generation == 0) {
        return core::Result<std::string>::Failure(
            Invalid("A valid opaque storage location is required."));
    }
    return core::Result<std::string>::Success(
        std::string(kDestinationPrefix) + EncodeHex(location.provider_id) +
        "/" + EncodeHex(location.opaque_location_id) + "/" +
        std::to_string(mount_generation));
}

core::Result<BackupArchiveDirectoryHandle>
RegisteredBackupArchiveLocationProvider::OpenDestinationDirectoryHandle(
    const std::string& destination_reference) {
    auto parsed = ParseReference(destination_reference, false);
    if (!parsed.ok())
        return core::Result<BackupArchiveDirectoryHandle>::Failure(parsed.error());

    auto opened = directories_.OpenLocationDirectory(parsed.value().location);
    if (!opened.ok()) {
        if (opened.error().code == core::ErrorCode::kTargetNotFound)
            return core::Result<BackupArchiveDirectoryHandle>::Failure(Missing());
        return core::Result<BackupArchiveDirectoryHandle>::Failure(opened.error());
    }
    const int fd = opened.value().fd;
    struct stat info {};
    if (fd < 0 || opened.value().mount_generation != parsed.value().mount_generation ||
        fstat(fd, &info) != 0 || !S_ISDIR(info.st_mode)) {
        if (fd >= 0) close(fd);
        return core::Result<BackupArchiveDirectoryHandle>::Failure(
            IoFailure("Trusted storage broker returned an invalid directory descriptor."));
    }
    return core::Result<BackupArchiveDirectoryHandle>::Success(
        {fd, opened.value().lifetime});
}

core::Result<BackupArchiveDirectoryHandle>
RegisteredBackupArchiveLocationProvider::OpenBackupDirectoryHandle(
    const std::string& backup_reference) {
    auto parsed = ParseReference(backup_reference, true);
    if (!parsed.ok())
        return core::Result<BackupArchiveDirectoryHandle>::Failure(parsed.error());

    auto opened = directories_.OpenLocationDirectory(parsed.value().location);
    if (!opened.ok()) {
        if (opened.error().code == core::ErrorCode::kTargetNotFound)
            return core::Result<BackupArchiveDirectoryHandle>::Failure(Missing());
        return core::Result<BackupArchiveDirectoryHandle>::Failure(opened.error());
    }
    const int root_fd = opened.value().fd;
    struct stat root_info {};
    if (root_fd < 0 ||
        opened.value().mount_generation != parsed.value().mount_generation ||
        fstat(root_fd, &root_info) != 0 || !S_ISDIR(root_info.st_mode)) {
        if (root_fd >= 0) close(root_fd);
        return core::Result<BackupArchiveDirectoryHandle>::Failure(
            IoFailure("Trusted storage broker returned an invalid destination descriptor."));
    }

    const int backup_fd = openat(root_fd,
        parsed.value().archive_directory_name.c_str(),
        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    const int open_error = errno;
    close(root_fd);
    if (backup_fd < 0) {
        if (open_error == ENOENT) {
            return core::Result<BackupArchiveDirectoryHandle>::Failure(
                {core::ErrorCode::kTargetNotFound,
                 "The requested backup archive does not exist.",
                 "registered-backup-location-provider", false, false});
        }
        return core::Result<BackupArchiveDirectoryHandle>::Failure(IoFailure(
            "Unable to open backup archive directory without following symlinks."));
    }
    struct stat backup_info {};
    if (fstat(backup_fd, &backup_info) != 0 || !S_ISDIR(backup_info.st_mode)) {
        close(backup_fd);
        return core::Result<BackupArchiveDirectoryHandle>::Failure(
            IoFailure("Opened backup archive is not a directory."));
    }
    return core::Result<BackupArchiveDirectoryHandle>::Success(
        {backup_fd, opened.value().lifetime});
}

core::Result<int>
RegisteredBackupArchiveLocationProvider::OpenDestinationDirectory(
    const std::string& destination_reference) {
    auto opened = OpenDestinationDirectoryHandle(destination_reference);
    if (!opened.ok()) return core::Result<int>::Failure(opened.error());
    return core::Result<int>::Success(opened.value().fd);
}

core::Result<int>
RegisteredBackupArchiveLocationProvider::OpenBackupDirectory(
    const std::string& backup_reference) {
    auto opened = OpenBackupDirectoryHandle(backup_reference);
    if (!opened.ok()) return core::Result<int>::Failure(opened.error());
    return core::Result<int>::Success(opened.value().fd);
}

core::Result<std::string>
RegisteredBackupArchiveLocationProvider::DestinationReferenceForBackup(
    const std::string& backup_reference) {
    auto parsed = ParseReference(backup_reference, true);
    if (!parsed.ok()) return core::Result<std::string>::Failure(parsed.error());
    return MakeDestinationReference(
        parsed.value().location, parsed.value().mount_generation);
}

core::Result<std::string>
RegisteredBackupArchiveLocationProvider::MakeBackupReference(
    const std::string& destination_reference,
    const std::string& archive_directory_name) {
    if (!ValidArchiveDirectoryName(archive_directory_name)) {
        return core::Result<std::string>::Failure(
            Invalid("Published archive directory name is invalid."));
    }
    auto parsed = ParseReference(destination_reference, false);
    if (!parsed.ok()) return core::Result<std::string>::Failure(parsed.error());

    // A reference is issued only for an existing real directory beneath the
    // registered root. This check is repeated when the reference is opened.
    auto opened = directories_.OpenLocationDirectory(parsed.value().location);
    if (!opened.ok()) return core::Result<std::string>::Failure(opened.error());
    const int root_fd = opened.value().fd;
    struct stat root_info {};
    if (root_fd < 0 ||
        opened.value().mount_generation != parsed.value().mount_generation ||
        fstat(root_fd, &root_info) != 0 || !S_ISDIR(root_info.st_mode)) {
        if (root_fd >= 0) close(root_fd);
        return core::Result<std::string>::Failure(
            IoFailure("Trusted storage broker returned an invalid destination descriptor."));
    }
    const int archive_fd = openat(root_fd, archive_directory_name.c_str(),
        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    const int open_error = errno;
    close(root_fd);
    if (archive_fd < 0) {
        if (open_error == ENOENT) {
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kTargetNotFound,
                 "Published backup directory could not be found.",
                 "registered-backup-location-provider", false, false});
        }
        return core::Result<std::string>::Failure(IoFailure(
            "Unable to verify published backup directory."));
    }
    close(archive_fd);

    return core::Result<std::string>::Success(
        std::string(kBackupPrefix) + EncodeHex(parsed.value().location.provider_id) +
        "/" + EncodeHex(parsed.value().location.opaque_location_id) +
        "/" + std::to_string(parsed.value().mount_generation) +
        "/" + archive_directory_name);
}

}  // namespace adamz::backup
