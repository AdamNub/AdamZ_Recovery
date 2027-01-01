#include "adamz/backup/posix_backup_archive_store.h"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <limits>
#include <set>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <utility>

namespace adamz::backup {
namespace {
struct ScopedDir {
    explicit ScopedDir(DIR* stream = nullptr) noexcept : directory(stream) {}
    ~ScopedDir() { Close(); }
    ScopedDir(const ScopedDir&) = delete;
    ScopedDir& operator=(const ScopedDir&) = delete;
    DIR* get() const noexcept { return directory; }
    void Close() noexcept { if (directory != nullptr) { closedir(directory); directory = nullptr; } }
    DIR* directory{nullptr};
};

constexpr std::uint32_t kMaximumChunkBytes = 1024U * 1024U;
constexpr std::size_t kMaximumManifestBytes = 128U * 1024U;
constexpr std::uint32_t kMaximumManifestItems = 256;
constexpr char kManifestMagic[] = "ADAMZBK1";

core::Error IoError(const std::string& action) {
    return {core::ErrorCode::kIoFailure,
            action + ": " + std::strerror(errno),
            "posix-backup-archive", true, false};
}
core::Error Invalid(const std::string& message) {
    return {core::ErrorCode::kInvalidArgument, message,
            "posix-backup-archive", false, false};
}
core::Error Integrity(const std::string& message) {
    return {core::ErrorCode::kIntegrityFailure, message,
            "posix-backup-archive", false, false};
}

struct ScopedFd {
    explicit ScopedFd(int descriptor = -1) : fd(descriptor) {}
    ~ScopedFd() { Close(); }
    void Close() { if (fd >= 0) { close(fd); fd = -1; } }
    ScopedFd(const ScopedFd&) = delete;
    ScopedFd& operator=(const ScopedFd&) = delete;
    int fd{-1};
};


// Publish a directory without ever replacing an existing archive. There is
// deliberately no check-then-rename fallback: that would reintroduce a race.
int RenameDirectoryNoReplace(int old_directory, const char* old_name,
                             int new_directory, const char* new_name) {
#if defined(SYS_renameat2)
#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE (1U << 0)
#endif
    return static_cast<int>(syscall(SYS_renameat2, old_directory, old_name,
                                    new_directory, new_name, RENAME_NOREPLACE));
#elif defined(__NR_renameat2)
#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE (1U << 0)
#endif
    return static_cast<int>(syscall(__NR_renameat2, old_directory, old_name,
                                    new_directory, new_name, RENAME_NOREPLACE));
#else
    (void)old_directory;
    (void)old_name;
    (void)new_directory;
    (void)new_name;
    errno = ENOTSUP;
    return -1;
#endif
}

bool IsDirectoryFd(int fd) {
    struct stat info {};
    return fd >= 0 && fstat(fd, &info) == 0 && S_ISDIR(info.st_mode);
}

bool IsSafeToken(const std::string& value) {
    if (value.empty() || value.size() > 64) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '-' || c == '_';
    });
}

bool IsSafePartitionName(const std::string& value) {
    if (value.empty() || value.size() > 128 || value == "." || value == ".." ||
        value == "manifest.bin" || value == "manifest.tmp") return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
    });
}

bool IsHexDigest(const std::string& value) {
    return value.size() == 64 &&
        std::all_of(value.begin(), value.end(), [](unsigned char c) {
            return (c >= '0' && c <= '9') ||
                   (c >= 'a' && c <= 'f') ||
                   (c >= 'A' && c <= 'F');
        });
}


bool ValidUtc(const std::string& value) {
    if (value.size() != 20 || value[4] != '-' || value[7] != '-' ||
        value[10] != 'T' || value[13] != ':' || value[16] != ':' ||
        value[19] != 'Z') return false;
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (i == 4 || i == 7 || i == 10 || i == 13 || i == 16 || i == 19) continue;
        if (value[i] < '0' || value[i] > '9') return false;
    }
    const auto number = [&](std::size_t offset, std::size_t count) {
        unsigned int result = 0;
        for (std::size_t i = 0; i < count; ++i)
            result = result * 10U + static_cast<unsigned int>(value[offset + i] - '0');
        return result;
    };
    const unsigned int year = number(0, 4);
    const unsigned int month = number(5, 2);
    const unsigned int day = number(8, 2);
    const unsigned int hour = number(11, 2);
    const unsigned int minute = number(14, 2);
    const unsigned int second = number(17, 2);
    if (year == 0 || month == 0 || month > 12 || hour > 23 ||
        minute > 59 || second > 59) return false;
    constexpr unsigned int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    const unsigned int maximum_day = days[month - 1] + ((month == 2 && leap) ? 1U : 0U);
    return day >= 1 && day <= maximum_day;
}

bool ValidManifest(const BackupManifest& manifest) {
    if (manifest.format_version != 1 || manifest.device_identity.empty() ||
        manifest.device_identity.size() > 256 ||
        !ValidUtc(manifest.created_at_utc) || manifest.encrypted ||
        !manifest.crypto_profile.empty() || manifest.items.empty() ||
        manifest.items.size() > kMaximumManifestItems) return false;
    std::set<std::string> names;
    for (const auto& item : manifest.items) {
        if (!IsSafePartitionName(item.logical_partition) ||
            item.size_bytes == 0 || !IsHexDigest(item.content_digest) ||
            !names.insert(item.logical_partition).second) return false;
    }
    return true;
}

bool WriteAll(int fd, const std::uint8_t* data, std::size_t length) {
    std::size_t offset = 0;
    while (offset < length) {
        const auto written = write(fd, data + offset, length - offset);
        if (written < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (written == 0) {
            errno = EIO;
            return false;
        }
        offset += static_cast<std::size_t>(written);
    }
    return true;
}

bool PreadAll(int fd, std::uint8_t* data, std::size_t length,
              std::uint64_t file_offset) {
    std::size_t done = 0;
    while (done < length) {
        const auto amount = pread(fd, data + done, length - done,
                                  static_cast<off_t>(file_offset + done));
        if (amount < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (amount == 0) {
            errno = EIO;
            return false;
        }
        done += static_cast<std::size_t>(amount);
    }
    return true;
}

void AppendU32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (unsigned int i = 0; i < 4; ++i)
        out.push_back(static_cast<std::uint8_t>((value >> (i * 8)) & 0xff));
}
void AppendU64(std::vector<std::uint8_t>& out, std::uint64_t value) {
    for (unsigned int i = 0; i < 8; ++i)
        out.push_back(static_cast<std::uint8_t>((value >> (i * 8)) & 0xff));
}
void AppendString(std::vector<std::uint8_t>& out, const std::string& value) {
    AppendU32(out, static_cast<std::uint32_t>(value.size()));
    out.insert(out.end(), value.begin(), value.end());
}

bool ReadU32(const std::vector<std::uint8_t>& bytes, std::size_t& offset,
             std::uint32_t& value) {
    if (offset > bytes.size() || bytes.size() - offset < 4) return false;
    value = 0;
    for (unsigned int i = 0; i < 4; ++i)
        value |= static_cast<std::uint32_t>(bytes[offset++]) << (i * 8);
    return true;
}
bool ReadU64(const std::vector<std::uint8_t>& bytes, std::size_t& offset,
             std::uint64_t& value) {
    if (offset > bytes.size() || bytes.size() - offset < 8) return false;
    value = 0;
    for (unsigned int i = 0; i < 8; ++i)
        value |= static_cast<std::uint64_t>(bytes[offset++]) << (i * 8);
    return true;
}
bool ReadString(const std::vector<std::uint8_t>& bytes, std::size_t& offset,
                std::size_t maximum, std::string& value) {
    std::uint32_t length = 0;
    if (!ReadU32(bytes, offset, length) || length > maximum ||
        offset > bytes.size() || bytes.size() - offset < length) return false;
    value.assign(bytes.begin() + static_cast<std::ptrdiff_t>(offset),
                 bytes.begin() + static_cast<std::ptrdiff_t>(offset + length));
    offset += length;
    return true;
}

core::Result<std::vector<std::uint8_t>> SerializeManifest(
    const BackupManifest& manifest) {
    if (!ValidManifest(manifest)) {
        return core::Result<std::vector<std::uint8_t>>::Failure(
            Invalid("Backup manifest is malformed or requests unsupported encryption."));
    }
    std::vector<std::uint8_t> out;
    out.insert(out.end(), kManifestMagic, kManifestMagic + 8);
    AppendU32(out, manifest.format_version);
    AppendString(out, manifest.device_identity);
    AppendString(out, manifest.created_at_utc);
    out.push_back(manifest.encrypted ? 1 : 0);
    AppendString(out, manifest.crypto_profile);
    AppendU32(out, static_cast<std::uint32_t>(manifest.items.size()));
    for (const auto& item : manifest.items) {
        AppendString(out, item.logical_partition);
        AppendU64(out, item.size_bytes);
        AppendString(out, item.content_digest);
    }
    if (out.size() > kMaximumManifestBytes) {
        return core::Result<std::vector<std::uint8_t>>::Failure(
            Invalid("Serialized backup manifest exceeds the size limit."));
    }
    return core::Result<std::vector<std::uint8_t>>::Success(std::move(out));
}

core::Result<BackupManifest> DeserializeManifest(
    const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() < 8 || bytes.size() > kMaximumManifestBytes ||
        !std::equal(bytes.begin(), bytes.begin() + 8, kManifestMagic)) {
        return core::Result<BackupManifest>::Failure(
            Integrity("Backup manifest magic or size is invalid."));
    }
    std::size_t offset = 8;
    BackupManifest manifest;
    std::uint32_t count = 0;
    if (!ReadU32(bytes, offset, manifest.format_version) ||
        !ReadString(bytes, offset, 256, manifest.device_identity) ||
        !ReadString(bytes, offset, 20, manifest.created_at_utc) ||
        offset >= bytes.size() || bytes[offset] > 1) {
        return core::Result<BackupManifest>::Failure(
            Integrity("Backup manifest header is malformed."));
    }
    manifest.encrypted = bytes[offset++] != 0;
    if (!ReadString(bytes, offset, 128, manifest.crypto_profile) ||
        !ReadU32(bytes, offset, count) || count == 0 ||
        count > kMaximumManifestItems) {
        return core::Result<BackupManifest>::Failure(
            Integrity("Backup manifest item table is malformed."));
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        BackupItem item;
        if (!ReadString(bytes, offset, 128, item.logical_partition) ||
            !ReadU64(bytes, offset, item.size_bytes) ||
            !ReadString(bytes, offset, 64, item.content_digest)) {
            return core::Result<BackupManifest>::Failure(
                Integrity("Backup manifest item is truncated."));
        }
        manifest.items.push_back(std::move(item));
    }
    if (offset != bytes.size() || !ValidManifest(manifest)) {
        return core::Result<BackupManifest>::Failure(
            Integrity("Backup manifest contains invalid fields or trailing data."));
    }
    return core::Result<BackupManifest>::Success(std::move(manifest));
}

core::Result<bool> ValidateStagedDigests(
    int directory_fd, const BackupManifest& manifest,
    IBackupDigestProvider& digests) {
    for (const auto& item : manifest.items) {
        const int raw = openat(directory_fd, item.logical_partition.c_str(),
            O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
        if (raw < 0) {
            return core::Result<bool>::Failure(
                Integrity("Staged partition could not be opened for digest verification."));
        }
        ScopedFd file(raw);
        struct stat info {};
        if (fstat(file.fd, &info) != 0 || !S_ISREG(info.st_mode) ||
            info.st_nlink != 1 || info.st_size < 0 ||
            static_cast<std::uint64_t>(info.st_size) != item.size_bytes) {
            return core::Result<bool>::Failure(
                Integrity("Staged partition identity or size changed during digest verification."));
        }
        auto created = digests.CreateSha256();
        if (!created.ok()) return core::Result<bool>::Failure(created.error());
        auto digest = std::move(created.value());
        if (!digest) {
            return core::Result<bool>::Failure(
                {core::ErrorCode::kInternalError,
                 "Digest provider returned an empty SHA-256 session.",
                 "posix-backup-archive", false, false});
        }
        std::uint64_t offset = 0;
        while (offset < item.size_bytes) {
            const auto length = static_cast<std::size_t>(
                std::min<std::uint64_t>(item.size_bytes - offset, kMaximumChunkBytes));
            std::vector<std::uint8_t> chunk(length);
            if (!PreadAll(file.fd, chunk.data(), length, offset)) {
                return core::Result<bool>::Failure(
                    IoError("read staged partition for digest verification"));
            }
            auto updated = digest->Update(chunk);
            if (!updated.ok()) return core::Result<bool>::Failure(updated.error());
            if (!updated.value()) {
                return core::Result<bool>::Failure(
                    Integrity("Staged partition digest update failed."));
            }
            offset += length;
        }
        auto actual = digest->Finish();
        if (!actual.ok()) return core::Result<bool>::Failure(actual.error());
        if (actual.value() != item.content_digest) {
            return core::Result<bool>::Failure(
                Integrity("Staged partition content digest does not match the manifest."));
        }
    }
    return core::Result<bool>::Success(true);
}

bool ValidateStagedFiles(int directory_fd, const BackupManifest& manifest) {
    std::set<std::string> expected;
    for (const auto& item : manifest.items) {
        expected.insert(item.logical_partition);
        const int raw = openat(directory_fd, item.logical_partition.c_str(),
                               O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
        if (raw < 0) return false;
        ScopedFd file(raw);
        struct stat info {};
        if (fstat(file.fd, &info) != 0 || !S_ISREG(info.st_mode) ||
            info.st_nlink != 1 || info.st_size < 0 ||
            static_cast<std::uint64_t>(info.st_size) != item.size_bytes) {
            errno = EIO;
            return false;
        }
    }

    // Keep directory enumeration independent of the caller's shared offset.
    const int duplicate = openat(directory_fd, ".",
        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (duplicate < 0) return false;
    ScopedDir directory(fdopendir(duplicate));
    if (directory.get() == nullptr) {
        close(duplicate);
        return false;
    }
    bool valid = true;
    for (;;) {
        errno = 0;
        auto* entry = readdir(directory.get());
        if (entry == nullptr) {
            if (errno != 0) valid = false;
            break;
        }
        const std::string name(entry->d_name);
        if (name == "." || name == "..") continue;
        if (!expected.count(name)) {
            valid = false;
            break;
        }
    }
    directory.Close();
    return valid;
}
}  // namespace

core::Result<std::string> PosixBackupArchiveStore::Begin(
    const std::string& destination_reference, const std::string& hardware_id,
    std::uint64_t catalog_generation) {
    if (destination_reference.empty() || destination_reference.size() > 1024 ||
        hardware_id.empty() || hardware_id.size() > 256 || catalog_generation == 0) {
        return core::Result<std::string>::Failure(
            Invalid("Backup destination, device identity, or catalog generation is invalid."));
    }
    auto token = [&]() -> core::Result<std::string> {
        try { return tokens_.GenerateToken(); }
        catch (...) {
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kInternalError,
                 "Token provider raised an exception while starting the backup transaction.",
                 "posix-backup-archive", false, false});
        }
    }();
    if (!token.ok()) return core::Result<std::string>::Failure(token.error());
    if (!IsSafeToken(token.value())) {
        return core::Result<std::string>::Failure(
            Invalid("Token provider returned a malformed transaction token."));
    }
    auto root_result = [&]() -> core::Result<BackupArchiveDirectoryHandle> {
        try { return locations_.OpenDestinationDirectoryHandle(destination_reference); }
        catch (...) {
            return core::Result<BackupArchiveDirectoryHandle>::Failure(
                {core::ErrorCode::kInternalError,
                 "Destination provider raised an exception while opening the backup destination.",
                 "posix-backup-archive", false, false});
        }
    }();
    if (!root_result.ok()) return core::Result<std::string>::Failure(root_result.error());
    auto root_handle = root_result.value();
    ScopedFd root(root_handle.fd);
    struct stat root_info {};
    if (root.fd < 0 || fstat(root.fd, &root_info) != 0 || !S_ISDIR(root_info.st_mode)) {
        return core::Result<std::string>::Failure(
            Invalid("Destination provider did not return an open directory."));
    }

    const std::string staging = ".adamz-tmp-" + token.value();
    const std::string transaction = "txn-" + token.value();
    if (mkdirat(root.fd, staging.c_str(), 0700) != 0) {
        return core::Result<std::string>::Failure(IoError("create backup staging directory"));
    }
    if (fsync(root.fd) != 0) {
        const int sync_error = errno;
        if (unlinkat(root.fd, staging.c_str(), AT_REMOVEDIR) != 0 ||
            fsync(root.fd) != 0) {
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kRecoveryRequired,
                 "Backup staging initialization could not be durably rolled back; inspect the destination before retrying.",
                 "posix-backup-archive", false, true});
        }
        errno = sync_error;
        return core::Result<std::string>::Failure(
            IoError("sync backup destination directory"));
    }

    try {
        std::lock_guard<std::mutex> lock(mutex_);
        if (transactions_.count(transaction)) {
            if (unlinkat(root.fd, staging.c_str(), AT_REMOVEDIR) != 0 ||
                fsync(root.fd) != 0) {
                return core::Result<std::string>::Failure(
                    {core::ErrorCode::kRecoveryRequired,
                     "Transaction token collision occurred and staging cleanup could not be confirmed.",
                     "posix-backup-archive", false, true});
            }
            return core::Result<std::string>::Failure(
                Invalid("Transaction token collision; no transaction was started."));
        }
        transactions_.emplace(transaction, Transaction{
            destination_reference, staging, hardware_id, catalog_generation, false});
        return core::Result<std::string>::Success(transaction);
    } catch (...) {
        if (unlinkat(root.fd, staging.c_str(), AT_REMOVEDIR) != 0 ||
            fsync(root.fd) != 0) {
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kRecoveryRequired,
                 "Transaction registration failed and staging cleanup could not be confirmed.",
                 "posix-backup-archive", false, true});
        }
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kInternalError,
             "Transaction registration failed; staging was safely removed.",
             "posix-backup-archive", false, false});
    }
}

core::Result<bool> PosixBackupArchiveStore::WriteChunk(
    const std::string& transaction_reference, const std::string& logical_partition,
    std::uint64_t offset, const std::vector<std::uint8_t>& bytes) {
    try {
    if (!IsSafePartitionName(logical_partition) || bytes.empty() ||
        bytes.size() > kMaximumChunkBytes ||
        offset > static_cast<std::uint64_t>(std::numeric_limits<off_t>::max()) ||
        bytes.size() > static_cast<std::uint64_t>(std::numeric_limits<off_t>::max()) - offset) {
        return core::Result<bool>::Failure(
            Invalid("Backup partition name or chunk size is invalid."));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto transaction = transactions_.find(transaction_reference);
    if (transaction == transactions_.end()) {
        return core::Result<bool>::Failure(
            Invalid("Backup transaction reference is unknown."));
    }
    if (transaction->second.failed) {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "Backup transaction is poisoned after an incomplete write and must be aborted.",
             "posix-backup-archive", false, true});
    }

    auto root_result = [&]() -> core::Result<BackupArchiveDirectoryHandle> {
        try { return locations_.OpenDestinationDirectoryHandle(
            transaction->second.destination_reference); }
        catch (...) {
            transaction->second.failed = true;
            return core::Result<BackupArchiveDirectoryHandle>::Failure(
                {core::ErrorCode::kInternalError,
                 "Destination provider raised an exception while opening the backup destination.",
                 "posix-backup-archive", false, false});
        }
    }();
    if (!root_result.ok()) return core::Result<bool>::Failure(root_result.error());
    auto root_handle = root_result.value();
    ScopedFd root(root_handle.fd);
    if (!IsDirectoryFd(root.fd)) {
        return core::Result<bool>::Failure(Invalid("Destination provider returned a non-directory descriptor."));
    }
    const int raw_directory = openat(root.fd, transaction->second.staging_directory.c_str(),
        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (raw_directory < 0) {
        return core::Result<bool>::Failure(IoError("open backup staging directory"));
    }
    ScopedFd directory(raw_directory);

    int flags = O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW;
    if (offset == 0) flags |= O_CREAT | O_EXCL;
    const int raw_file = openat(directory.fd, logical_partition.c_str(), flags, 0600);
    if (raw_file < 0) {
        return core::Result<bool>::Failure(IoError("open backup partition file"));
    }
    ScopedFd file(raw_file);
    struct stat info {};
    if (fstat(file.fd, &info) != 0 || !S_ISREG(info.st_mode) ||
        info.st_size < 0 || static_cast<std::uint64_t>(info.st_size) != offset) {
        return core::Result<bool>::Failure(
            Invalid("Backup chunk offset does not match the existing regular file size."));
    }

    std::size_t written = 0;
    while (written < bytes.size()) {
        const auto result = pwrite(file.fd, bytes.data() + written,
                                   bytes.size() - written,
                                   static_cast<off_t>(offset + written));
        if (result < 0) {
            if (errno == EINTR) continue;
            transaction->second.failed = true;
            return core::Result<bool>::Failure(IoError("write backup partition chunk"));
        }
        if (result == 0) {
            errno = EIO;
            transaction->second.failed = true;
            return core::Result<bool>::Failure(IoError("write backup partition chunk"));
        }
        written += static_cast<std::size_t>(result);
    }
    if (fsync(file.fd) != 0 || fsync(directory.fd) != 0) {
        transaction->second.failed = true;
        return core::Result<bool>::Failure(IoError("sync backup partition chunk"));
    }
    return core::Result<bool>::Success(true);
    } catch (...) {
        try {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto found = transactions_.find(transaction_reference);
            if (found != transactions_.end()) found->second.failed = true;
        } catch (...) {
        }
        return core::Result<bool>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "Unexpected exception during partition chunk write; transaction is poisoned and must be aborted.",
             "posix-backup-archive", false, true});
    }
}

core::Result<std::string> PosixBackupArchiveStore::Commit(
    const std::string& transaction_reference, const BackupManifest& manifest) {
    try {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto transaction = transactions_.find(transaction_reference);
    if (transaction == transactions_.end()) {
        return core::Result<std::string>::Failure(
            Invalid("Backup transaction reference is unknown."));
    }
    if (transaction->second.failed) {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "Backup transaction is poisoned after an incomplete write and must be aborted.",
             "posix-backup-archive", false, true});
    }
    if (!ValidManifest(manifest) ||
        manifest.device_identity != transaction->second.hardware_id) {
        return core::Result<std::string>::Failure(
            Invalid("Backup manifest does not match the verified transaction identity."));
    }
    auto serialized = SerializeManifest(manifest);
    if (!serialized.ok()) return core::Result<std::string>::Failure(serialized.error());

    auto root_result = [&]() -> core::Result<BackupArchiveDirectoryHandle> {
        try { return locations_.OpenDestinationDirectoryHandle(
            transaction->second.destination_reference); }
        catch (...) {
            return core::Result<BackupArchiveDirectoryHandle>::Failure(
                {core::ErrorCode::kInternalError,
                 "Destination provider raised an exception while opening the backup destination.",
                 "posix-backup-archive", false, false});
        }
    }();
    if (!root_result.ok()) return core::Result<std::string>::Failure(root_result.error());
    auto root_handle = root_result.value();
    ScopedFd root(root_handle.fd);
    if (!IsDirectoryFd(root.fd)) {
        return core::Result<std::string>::Failure(Invalid("Destination provider returned a non-directory descriptor."));
    }
    const int raw_directory = openat(root.fd, transaction->second.staging_directory.c_str(),
        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (raw_directory < 0) {
        return core::Result<std::string>::Failure(IoError("open backup staging directory for commit"));
    }
    ScopedFd directory(raw_directory);
    if (!ValidateStagedFiles(directory.fd, manifest)) {
        return core::Result<std::string>::Failure(
            Integrity("Staged backup files do not exactly match the manifest."));
    }
    auto digest_validation = ValidateStagedDigests(directory.fd, manifest, digests_);
    if (!digest_validation.ok())
        return core::Result<std::string>::Failure(digest_validation.error());
    if (!digest_validation.value())
        return core::Result<std::string>::Failure(
            Integrity("Staged backup partition digest validation failed."));

    const int raw_manifest = openat(directory.fd, "manifest.tmp",
        O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (raw_manifest < 0) {
        return core::Result<std::string>::Failure(IoError("create backup manifest"));
    }
    ScopedFd manifest_file(raw_manifest);
    if (!WriteAll(manifest_file.fd, serialized.value().data(), serialized.value().size()) ||
        fsync(manifest_file.fd) != 0) {
        return core::Result<std::string>::Failure(IoError("write backup manifest"));
    }
    manifest_file.Close();

    if (RenameDirectoryNoReplace(directory.fd, "manifest.tmp",
                                 directory.fd, "manifest.bin") != 0) {
        if (errno == EEXIST) {
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kPreconditionFailed,
                 "Backup manifest destination already exists; the existing entry was preserved.",
                 "posix-backup-archive", false, false});
        }
        if (errno == ENOSYS || errno == EINVAL || errno == EOPNOTSUPP ||
            errno == ENOTSUP) {
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kUnsupportedCapability,
                 "Filesystem or kernel does not support atomic no-replace manifest publication.",
                 "posix-backup-archive", false, false});
        }
        return core::Result<std::string>::Failure(IoError("publish backup manifest"));
    }
    if (fsync(directory.fd) != 0) {
        return core::Result<std::string>::Failure(IoError("sync published backup manifest"));
    }

    auto token = [&]() -> core::Result<std::string> {
        try { return tokens_.GenerateToken(); }
        catch (...) {
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kInternalError,
                 "Token provider raised an exception while finalizing the backup archive.",
                 "posix-backup-archive", false, false});
        }
    }();
    if (!token.ok()) return core::Result<std::string>::Failure(token.error());
    if (!IsSafeToken(token.value())) {
        return core::Result<std::string>::Failure(
            Invalid("Token provider returned a malformed archive token."));
    }
    const std::string final_directory = "backup-" + token.value();
    // Allocate/copy all post-publication reference inputs before the rename.
    const std::string destination_reference = transaction->second.destination_reference;
    struct stat opened_stage {};
    struct stat named_stage {};
    if (fstat(directory.fd, &opened_stage) != 0 ||
        fstatat(root.fd, transaction->second.staging_directory.c_str(),
                &named_stage, AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISDIR(named_stage.st_mode) ||
        opened_stage.st_dev != named_stage.st_dev ||
        opened_stage.st_ino != named_stage.st_ino) {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "Backup staging directory identity changed before publication; staging was preserved.",
             "posix-backup-archive", false, true});
    }
    if (RenameDirectoryNoReplace(root.fd, transaction->second.staging_directory.c_str(),
                             root.fd, final_directory.c_str()) != 0) {
        if (errno == EEXIST) {
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kPreconditionFailed,
                 "Backup archive destination already exists; the existing archive was preserved.",
                 "posix-backup-archive", false, false});
        }
        if (errno == ENOSYS || errno == EINVAL || errno == EOPNOTSUPP ||
            errno == ENOTSUP) {
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kUnsupportedCapability,
                 "Filesystem or kernel does not support atomic no-replace archive publication.",
                 "posix-backup-archive", false, false});
        }
        return core::Result<std::string>::Failure(IoError("atomically publish backup archive"));
    }
    // Once rename succeeds, the staging name no longer exists. If the parent
    // directory sync fails, publication durability is uncertain and Abort()
    // must not be allowed to operate on the old staging name.
    if (fsync(root.fd) != 0) {
        transactions_.erase(transaction);
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "Backup archive was renamed, but destination durability could not be confirmed; inspect the published archive before retrying.",
             "posix-backup-archive", false, true});
    }

    transactions_.erase(transaction);
    auto reference = [&]() -> core::Result<std::string> {
        try { return locations_.MakeBackupReference(destination_reference, final_directory); }
        catch (...) {
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kRecoveryRequired,
                 "Backup archive was published, but the location provider raised an exception while creating its reference.",
                 "posix-backup-archive", false, true});
        }
    }();
    if (!reference.ok() || reference.value().empty() || reference.value().size() > 1024) {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "Backup archive committed, but an opaque backup reference could not be created.",
             "posix-backup-archive", false, true});
    }
    return reference;
    } catch (...) {
        bool active = false;
        try {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto found = transactions_.find(transaction_reference);
            if (found != transactions_.end()) {
                found->second.failed = true;
                active = true;
            }
        } catch (...) {
        }
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             active
                 ? "Unexpected exception during partition archive commit; transaction is poisoned and must be aborted."
                 : "Unexpected exception after partition archive publication; inspect the destination before retrying.",
             "posix-backup-archive", false, true});
    }
}

core::Result<bool> PosixBackupArchiveStore::Abort(
    const std::string& transaction_reference) {
    try {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto transaction = transactions_.find(transaction_reference);
    if (transaction == transactions_.end()) {
        return core::Result<bool>::Success(false);
    }
    auto root_result = [&]() -> core::Result<BackupArchiveDirectoryHandle> {
        try { return locations_.OpenDestinationDirectoryHandle(
            transaction->second.destination_reference); }
        catch (...) {
            return core::Result<BackupArchiveDirectoryHandle>::Failure(
                {core::ErrorCode::kRecoveryRequired,
                 "Destination provider raised an exception during abort; transaction cleanup must be retried.",
                 "posix-backup-archive", false, true});
        }
    }();
    if (!root_result.ok()) return core::Result<bool>::Failure(root_result.error());
    auto root_handle = root_result.value();
    ScopedFd root(root_handle.fd);
    const int raw_directory = openat(root.fd, transaction->second.staging_directory.c_str(),
        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (raw_directory < 0) return core::Result<bool>::Failure(IoError("open backup staging directory"));
    ScopedFd directory(raw_directory);

    const int duplicate = openat(directory.fd, ".",
        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (duplicate < 0) return core::Result<bool>::Failure(IoError("open backup staging stream"));
    ScopedDir entries(fdopendir(duplicate));
    if (entries.get() == nullptr) {
        close(duplicate);
        return core::Result<bool>::Failure(IoError("enumerate backup staging directory"));
    }
    bool removed = true;
    for (;;) {
        // Reset errno immediately before readdir: successful fstatat/unlinkat
        // calls may leave an older errno value behind.
        errno = 0;
        auto* entry = readdir(entries.get());
        if (entry == nullptr) {
            if (errno != 0) removed = false;
            break;
        }
        const std::string name(entry->d_name);
        if (name == "." || name == "..") continue;
        struct stat info {};
        if (fstatat(directory.fd, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0) {
            removed = false;
            break;
        }
        // Never recurse into or remove a directory from Abort(). Symlinks and
        // other non-directory entries are unlinked as entries, never followed.
        if (S_ISDIR(info.st_mode)) {
            errno = EISDIR;
            removed = false;
            break;
        }
        if (unlinkat(directory.fd, name.c_str(), 0) != 0) {
            removed = false;
            break;
        }
    }
    entries.Close();
    if (!removed) {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "Backup staging cleanup could not be completed safely.",
             "posix-backup-archive", false, true});
    }

    struct stat opened_stage {};
    struct stat named_stage {};
    if (fstat(directory.fd, &opened_stage) != 0 ||
        fstatat(root.fd, transaction->second.staging_directory.c_str(),
                &named_stage, AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISDIR(named_stage.st_mode) ||
        opened_stage.st_dev != named_stage.st_dev ||
        opened_stage.st_ino != named_stage.st_ino) {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "Backup staging directory identity changed during cleanup; the directory was preserved.",
             "posix-backup-archive", false, true});
    }

    directory.Close();
    if (unlinkat(root.fd, transaction->second.staging_directory.c_str(), AT_REMOVEDIR) != 0) {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "Backup staging directory could not be removed safely.",
             "posix-backup-archive", false, true});
    }
    if (fsync(root.fd) != 0) {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "Backup staging directory was removed, but destination durability could not be confirmed.",
             "posix-backup-archive", false, true});
    }
    transactions_.erase(transaction);
    return core::Result<bool>::Success(true);
    } catch (...) {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "Unexpected exception during partition archive abort; transaction state requires recovery.",
             "posix-backup-archive", false, true});
    }
}

core::Result<BackupManifest> PosixBackupArchiveStore::LoadManifest(
    const std::string& backup_reference) {
    try {
    if (backup_reference.empty() || backup_reference.size() > 1024) {
        return core::Result<BackupManifest>::Failure(Invalid("Backup reference is invalid."));
    }
    auto directory_result = locations_.OpenBackupDirectoryHandle(backup_reference);
    if (!directory_result.ok()) return core::Result<BackupManifest>::Failure(directory_result.error());
    auto directory_handle = directory_result.value();
    ScopedFd directory(directory_handle.fd);
    if (!IsDirectoryFd(directory.fd)) {
        return core::Result<BackupManifest>::Failure(Invalid("Backup provider returned a non-directory descriptor."));
    }
    const int raw_manifest = openat(directory.fd, "manifest.bin",
        O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (raw_manifest < 0) {
        return core::Result<BackupManifest>::Failure(IoError("open backup manifest"));
    }
    ScopedFd file(raw_manifest);
    struct stat info {};
    if (fstat(file.fd, &info) != 0 || !S_ISREG(info.st_mode) ||
        info.st_size <= 0 || static_cast<std::uint64_t>(info.st_size) > kMaximumManifestBytes) {
        return core::Result<BackupManifest>::Failure(
            Integrity("Backup manifest file type or size is invalid."));
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(info.st_size));
    if (!PreadAll(file.fd, bytes.data(), bytes.size(), 0)) {
        return core::Result<BackupManifest>::Failure(IoError("read backup manifest"));
    }
    return DeserializeManifest(bytes);
    } catch (...) {
        return core::Result<BackupManifest>::Failure(
            {core::ErrorCode::kInternalError,
             "Unexpected exception while loading the partition backup manifest.",
             "posix-backup-archive", false, false});
    }
}

core::Result<std::vector<std::uint8_t>> PosixBackupArchiveStore::ReadChunk(
    const std::string& backup_reference, const std::string& logical_partition,
    std::uint64_t offset, std::uint32_t length) {
    try {
    if (backup_reference.empty() || backup_reference.size() > 1024 ||
        !IsSafePartitionName(logical_partition) || length == 0 ||
        length > kMaximumChunkBytes) {
        return core::Result<std::vector<std::uint8_t>>::Failure(
            Invalid("Backup reference, partition name, or read length is invalid."));
    }
    auto directory_result = locations_.OpenBackupDirectoryHandle(backup_reference);
    if (!directory_result.ok()) {
        return core::Result<std::vector<std::uint8_t>>::Failure(directory_result.error());
    }
    auto directory_handle = directory_result.value();
    ScopedFd directory(directory_handle.fd);
    if (!IsDirectoryFd(directory.fd)) {
        return core::Result<std::vector<std::uint8_t>>::Failure(Invalid("Backup provider returned a non-directory descriptor."));
    }
    const int raw_file = openat(directory.fd, logical_partition.c_str(),
        O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (raw_file < 0) {
        return core::Result<std::vector<std::uint8_t>>::Failure(IoError("open backup partition"));
    }
    ScopedFd file(raw_file);
    struct stat info {};
    if (fstat(file.fd, &info) != 0 || !S_ISREG(info.st_mode) ||
        info.st_nlink != 1 || info.st_size < 0 ||
        offset > static_cast<std::uint64_t>(info.st_size) ||
        length > static_cast<std::uint64_t>(info.st_size) - offset) {
        return core::Result<std::vector<std::uint8_t>>::Failure(
            Integrity("Backup partition file type or requested range is invalid."));
    }
    std::vector<std::uint8_t> bytes(length);
    if (!PreadAll(file.fd, bytes.data(), bytes.size(), offset)) {
        return core::Result<std::vector<std::uint8_t>>::Failure(IoError("read backup partition"));
    }
    return core::Result<std::vector<std::uint8_t>>::Success(std::move(bytes));
    } catch (...) {
        return core::Result<std::vector<std::uint8_t>>::Failure(
            {core::ErrorCode::kInternalError,
             "Unexpected exception while reading a partition backup chunk.",
             "posix-backup-archive", false, false});
    }
}


core::Result<std::uint32_t> PosixBackupArchiveStore::RecoverStaleTransactions(
    const std::string& destination_reference) {
    try {
    if (destination_reference.empty() || destination_reference.size() > 1024) {
        return core::Result<std::uint32_t>::Failure(
            Invalid("Backup destination reference is invalid."));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    auto root_result = locations_.OpenDestinationDirectoryHandle(destination_reference);
    if (!root_result.ok()) return core::Result<std::uint32_t>::Failure(root_result.error());
    auto root_handle = root_result.value();
    ScopedFd root(root_handle.fd);
    if (!IsDirectoryFd(root.fd)) {
        return core::Result<std::uint32_t>::Failure(
            Invalid("Destination provider returned a non-directory descriptor."));
    }

    // Recovery may be called repeatedly on the same registered root. A dup
    // shares its directory offset and could make later scans miss stale stages.
    const int duplicate = openat(root.fd, ".",
        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (duplicate < 0) {
        return core::Result<std::uint32_t>::Failure(IoError("open destination directory stream"));
    }
    ScopedDir entries(fdopendir(duplicate));
    if (entries.get() == nullptr) {
        close(duplicate);
        return core::Result<std::uint32_t>::Failure(IoError("enumerate destination directory"));
    }

    constexpr char kStagingPrefix[] = ".adamz-tmp-";
    bool orphan_stage_found = false;
    bool scan_failed = false;
    for (;;) {
        errno = 0;
        auto* entry = readdir(entries.get());
        if (entry == nullptr) {
            if (errno != 0) scan_failed = true;
            break;
        }

        const std::string name(entry->d_name);
        if (name == "." || name == ".." ||
            name.compare(0, sizeof(kStagingPrefix) - 1, kStagingPrefix) != 0) {
            continue;
        }

        const std::string token = name.substr(sizeof(kStagingPrefix) - 1);
        if (!IsSafeToken(token)) {
            scan_failed = true;
            break;
        }

        bool active = false;
        for (const auto& item : transactions_) {
            if (item.second.destination_reference == destination_reference &&
                item.second.staging_directory == name) {
                active = true;
                break;
            }
        }
        if (active) continue;

        // A process-local mutex cannot establish cross-process ownership or
        // prove that a stage is abandoned after a crash. Preserve every
        // unrecognized stage and require explicit recovery rather than
        // deleting files based only on its name or metadata.
        orphan_stage_found = true;
        break;
    }
    entries.Close();

    if (scan_failed) {
        return core::Result<std::uint32_t>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "Backup staging scan failed; no staging entries were removed.",
             "posix-backup-archive", false, false});
    }
    if (orphan_stage_found) {
        return core::Result<std::uint32_t>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "An unowned backup staging directory was preserved; cross-process transaction ownership and durable recovery are not available.",
             "posix-backup-archive", false, false});
    }
    return core::Result<std::uint32_t>::Success(0);
    } catch (...) {
        return core::Result<std::uint32_t>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "Unexpected exception during partition archive startup recovery; no uncertain stage was removed.",
             "posix-backup-archive", false, true});
    }
}


}  // namespace adamz::backup
