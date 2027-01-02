#include "adamz/diagnostics/posix_boot_diagnostics_store.h"
#include "adamz/diagnostics/posix_diagnostics_retention_manager.h"
#include "adamz/diagnostics/rom_diagnostic_record.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {
void WriteFile(const std::string& path, const std::vector<std::uint8_t>& bytes) {
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    assert(fd >= 0);
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const ssize_t count = write(fd, bytes.data() + offset, bytes.size() - offset);
        assert(count > 0);
        offset += static_cast<std::size_t>(count);
    }
    assert(fdatasync(fd) == 0);
    close(fd);
}
}

int main() {
    using namespace adamz::diagnostics;
    char path[] = "/tmp/adamz-retention-manager-XXXXXX";
    char* directory = mkdtemp(path);
    assert(directory != nullptr && chmod(directory, 0700) == 0);

    PosixBootDiagnosticsStore store(directory);
    assert(store.Initialize());
    BootDiagnosticEvent event;
    event.sequence = 1;
    event.timestamp_unix_seconds = 1000;
    event.boot_session_id = "recovery-session";
    event.severity = DiagnosticSeverity::kError;
    event.source = DiagnosticSource::kKernel;
    event.code = "OLD_EVENT";
    event.summary = "Oldest complete event";
    assert(store.Append(event));

    const std::string pstore_path = std::string(directory) +
        "/pstore-2000-dmesg-ramoops-0.log";
    WriteFile(pstore_path, std::vector<std::uint8_t>(128, 'p'));

    RomDiagnosticRecord rom;
    rom.type = RomDiagnosticRecordType::kBootFailure;
    rom.record_id = "rom-session-failure";
    rom.timestamp_unix_ms = 3000000;
    rom.monotonic_elapsed_ms = 10;
    rom.rom_install_id = "install-1";
    rom.rom_fingerprint = "test/device:15/BUILD/userdebug";
    rom.boot_session_id = "rom-session";
    rom.sequence = 1;
    rom.source = "init";
    rom.payload = {'r', 'o', 'm'};
    std::vector<std::uint8_t> encoded;
    assert(RomDiagnosticRecordCodec::Encode(rom, &encoded));
    const std::string rom_path = std::string(directory) + "/" +
                                 rom.record_id + ".azdr";
    WriteFile(rom_path, encoded);

    struct stat event_stat{};
    assert(stat((std::string(directory) + "/boot-diagnostics.bin").c_str(),
                &event_stat) == 0);
    assert(event_stat.st_size > 0);
    const std::uint64_t event_bytes = static_cast<std::uint64_t>(event_stat.st_size);
    const std::uint64_t total_before = event_bytes + 128 + encoded.size();
    assert(total_before < PosixDiagnosticsRetentionManager::kMaxArchiveBytes);

    const int dirfd = open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    assert(dirfd >= 0);
    const int lockfd = openat(dirfd, "boot-diagnostics.lock",
                              O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    assert(lockfd >= 0 && flock(lockfd, LOCK_EX) == 0);
    const std::uint64_t incoming =
        PosixDiagnosticsRetentionManager::kMaxArchiveBytes -
        (total_before - event_bytes);
    assert(PosixDiagnosticsRetentionManager::MakeRoomLocked(dirfd, incoming));
    assert(flock(lockfd, LOCK_UN) == 0);

    // The oldest event frame was evicted before the newer pstore and ROM
    // records. No record was truncated and the remaining files are intact.
    std::vector<BootDiagnosticEvent> recent;
    assert(store.ReadRecent(10, &recent));
    assert(recent.empty());
    struct stat retained{};
    assert(stat(pstore_path.c_str(), &retained) == 0 && retained.st_size == 128);
    assert(stat(rom_path.c_str(), &retained) == 0 &&
           static_cast<std::size_t>(retained.st_size) == encoded.size());

    // Oversized pstore snapshots are not treated as ordinary evictable
    // records. Fail closed and preserve the complete file for investigation.
    const std::string oversized_path = std::string(directory) +
        "/pstore-2002-dmesg-ramoops-1.log";
    WriteFile(oversized_path,
              std::vector<std::uint8_t>(512 * 1024 + 1, 'o'));
    assert(flock(lockfd, LOCK_EX) == 0);
    assert(!PosixDiagnosticsRetentionManager::MakeRoomLocked(dirfd, 0));
    assert(flock(lockfd, LOCK_UN) == 0);
    struct stat oversized_stat{};
    assert(stat(oversized_path.c_str(), &oversized_stat) == 0 &&
           oversized_stat.st_size == 512 * 1024 + 1);
    assert(unlink(oversized_path.c_str()) == 0);

    // Global retention orders complete records across the ROM spool and
    // recovery archive. The older ROM record is evicted before the newer
    // recovery pstore snapshot when a small test budget is exceeded.
    char spool_template[] = "/tmp/adamz-retention-spool-XXXXXX";
    char* spool_directory = mkdtemp(spool_template);
    assert(spool_directory != nullptr && chmod(spool_directory, 0700) == 0);
    RomDiagnosticRecord old_rom = rom;
    old_rom.type = RomDiagnosticRecordType::kLogSnapshot;
    old_rom.record_id = "old-rom-spool";
    old_rom.timestamp_unix_ms = 1000000;
    std::vector<std::uint8_t> old_encoded;
    assert(RomDiagnosticRecordCodec::Encode(old_rom, &old_encoded));
    const std::string old_spool_path = std::string(spool_directory) +
        "/" + old_rom.record_id + ".azdr";
    WriteFile(old_spool_path, old_encoded);
    const int spool_dirfd = open(spool_directory,
        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    assert(spool_dirfd >= 0);
    const int spool_lockfd = openat(spool_dirfd, ".adamz-rom-spool.lock",
        O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    assert(spool_lockfd >= 0 && flock(spool_lockfd, LOCK_EX) == 0);
    assert(flock(lockfd, LOCK_EX) == 0);
    const std::uint64_t global_budget = encoded.size() + 128;
    assert(PosixDiagnosticsRetentionManager::EnforceGlobalLocked(
        dirfd, spool_dirfd, geteuid(), global_budget));
    assert(access(old_spool_path.c_str(), F_OK) != 0);
    assert(stat(pstore_path.c_str(), &retained) == 0 && retained.st_size == 128);

    // Global retention must preserve boot lifecycle markers even when they
    // are older than recovery-side records.
    RomDiagnosticRecord boot_marker = rom;
    boot_marker.type = RomDiagnosticRecordType::kBootStart;
    boot_marker.record_id = "older-boot-start-marker";
    boot_marker.timestamp_unix_ms = 500000;
    boot_marker.sequence = 0;
    std::vector<std::uint8_t> marker_encoded;
    assert(RomDiagnosticRecordCodec::Encode(boot_marker, &marker_encoded));
    const std::string marker_spool_path = std::string(spool_directory) +
        "/" + boot_marker.record_id + ".azdr";
    WriteFile(marker_spool_path, marker_encoded);
    assert(PosixDiagnosticsRetentionManager::EnforceGlobalLocked(
        dirfd, spool_dirfd, geteuid(), encoded.size() + marker_encoded.size()));
    assert(access(marker_spool_path.c_str(), F_OK) == 0);
    assert(access(pstore_path.c_str(), F_OK) != 0);

    // A stale, unpublished ROM spool temporary makes global reconciliation
    // fail closed. It must not be counted as a record or trigger eviction.
    const std::string stale_temp_path = std::string(spool_directory) +
        "/.azdr-tmp-interrupted";
    WriteFile(stale_temp_path, {static_cast<std::uint8_t>('t')});
    assert(!PosixDiagnosticsRetentionManager::EnforceGlobalLocked(
        dirfd, spool_dirfd, geteuid(), global_budget));
    assert(access(stale_temp_path.c_str(), F_OK) == 0);
    assert(access(marker_spool_path.c_str(), F_OK) == 0);
    assert(unlink(stale_temp_path.c_str()) == 0);

    // A malformed committed-looking ROM record also fails closed. No valid
    // archive record is evicted while the spool contains an invalid entry.
    const std::string corrupt_spool_path = std::string(spool_directory) +
        "/corrupt-record.azdr";
    WriteFile(corrupt_spool_path, {static_cast<std::uint8_t>('x')});
    assert(!PosixDiagnosticsRetentionManager::EnforceGlobalLocked(
        dirfd, spool_dirfd, geteuid(), global_budget));
    assert(access(corrupt_spool_path.c_str(), F_OK) == 0);
    assert(access(marker_spool_path.c_str(), F_OK) == 0);
    assert(unlink(corrupt_spool_path.c_str()) == 0);

    assert(flock(spool_lockfd, LOCK_UN) == 0);
    close(spool_lockfd);
    close(spool_dirfd);
    assert(flock(lockfd, LOCK_UN) == 0);
    assert(unlink(marker_spool_path.c_str()) == 0);
    assert(unlink((std::string(spool_directory) + "/.adamz-rom-spool.lock").c_str()) == 0);
    assert(rmdir(spool_directory) == 0);

    // A hostile or corrupted archive directory with too many tiny records
    // fails closed before eviction; no record is removed to satisfy the scan.
    std::vector<std::string> tiny_paths;
    for (std::size_t i = 0; i < 4097; ++i) {
        const std::string tiny = std::string(directory) +
            "/pstore-2001-dmesg-record" + std::to_string(i) + ".log";
        WriteFile(tiny, {static_cast<std::uint8_t>('x')});
        tiny_paths.push_back(tiny);
    }
    assert(flock(lockfd, LOCK_EX) == 0);
    assert(!PosixDiagnosticsRetentionManager::MakeRoomLocked(dirfd, 0));
    assert(flock(lockfd, LOCK_UN) == 0);
    for (const auto& tiny : tiny_paths) assert(access(tiny.c_str(), F_OK) == 0);
    for (const auto& tiny : tiny_paths) assert(unlink(tiny.c_str()) == 0);
    close(lockfd);
    close(dirfd);

    if (access(pstore_path.c_str(), F_OK) == 0) assert(unlink(pstore_path.c_str()) == 0);
    assert(unlink(rom_path.c_str()) == 0);
    assert(unlink((std::string(directory) + "/boot-diagnostics.bin").c_str()) == 0);
    assert(unlink((std::string(directory) + "/boot-diagnostics.lock").c_str()) == 0);
    assert(rmdir(directory) == 0);
    return 0;
}
