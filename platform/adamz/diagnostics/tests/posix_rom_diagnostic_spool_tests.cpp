#include "adamz/diagnostics/posix_rom_diagnostic_spool.h"

#include <cassert>
#include <fcntl.h>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

int main() {
    using namespace adamz::diagnostics;
    char path[] = "/tmp/adamz-rom-spool-XXXXXX";
    char* directory = mkdtemp(path);
    assert(directory != nullptr);
    assert(chmod(directory, 0700) == 0);

    PosixRomDiagnosticSpool spool(directory, 900);
    assert(spool.Initialize());

    RomDiagnosticRecord first;
    first.type = RomDiagnosticRecordType::kBootStart;
    first.record_id = "boot1-start";
    first.timestamp_unix_ms = 1700000000000ULL;
    first.monotonic_elapsed_ms = 50;
    first.rom_install_id = "install-1";
    first.rom_fingerprint = "test/device:15/BUILD/userdebug";
    first.boot_session_id = "boot-1";
    first.sequence = 1;
    first.source = "init";
    first.payload = {'s', 't', 'a', 'r', 't'};
    assert(spool.Append(first));
    assert(spool.Append(first));  // byte-identical retry is idempotent

    auto conflict = first;
    conflict.payload = {'d', 'i', 'f', 'f'};
    assert(!spool.Append(conflict));  // record IDs cannot be reused

    auto second = first;
    second.record_id = "boot1-complete";
    second.type = RomDiagnosticRecordType::kBootComplete;
    second.sequence = 2;
    second.payload = {'d', 'o', 'n', 'e'};
    assert(spool.Append(second));

    auto third = first;
    third.record_id = "boot1-failure";
    third.type = RomDiagnosticRecordType::kBootFailure;
    third.timestamp_unix_ms += 2000;
    third.monotonic_elapsed_ms = 2500;
    third.sequence = 3;
    third.payload.assign(80, 120);
    assert(spool.Append(third));

    auto too_large = first;
    too_large.record_id = "too-large";
    too_large.sequence = 4;
    too_large.payload.assign(1000, 120);
    assert(!spool.Append(too_large));  // reject rather than truncate a record

    std::vector<RomDiagnosticRecord> records;
    assert(spool.ReadAll(&records));
    assert(records.size() == 3);
    bool retained_boot_start = false;
    for (const auto& record : records)
        if (record.record_id == first.record_id) retained_boot_start = true;
    assert(retained_boot_start);

    const std::string abandoned = std::string(directory) + "/.azdr-tmp-interrupted";
    const int abandoned_fd = open(abandoned.c_str(), O_WRONLY|O_CREAT|O_EXCL, 0600);
    assert(abandoned_fd >= 0);
    const char partial[] = "partial";
    assert(write(abandoned_fd, partial, sizeof(partial)) == sizeof(partial));
    assert(fsync(abandoned_fd) == 0);
    close(abandoned_fd);
    PosixRomDiagnosticSpool restarted(directory, 900);
    assert(restarted.Initialize());
    assert(access(abandoned.c_str(), F_OK) != 0);
    assert(restarted.ReadAll(&records));

    auto recovered = first;
    recovered.record_id = "boot1-recovered";
    recovered.type = RomDiagnosticRecordType::kAgentStatus;
    recovered.timestamp_unix_ms += 3000;
    recovered.monotonic_elapsed_ms = 3500;
    recovered.sequence = 4;
    recovered.payload = {'r', 'e', 'c', 'o', 'v'};
    std::vector<std::uint8_t> recovered_bytes;
    assert(RomDiagnosticRecordCodec::Encode(recovered, &recovered_bytes));
    const std::string recovered_temp = std::string(directory) + "/.azdr-tmp-boot1-recovered";
    const int recovered_fd = open(recovered_temp.c_str(), O_WRONLY|O_CREAT|O_EXCL, 0600);
    assert(recovered_fd >= 0);
    assert(write(recovered_fd, recovered_bytes.data(), recovered_bytes.size()) ==
           static_cast<ssize_t>(recovered_bytes.size()));
    assert(fdatasync(recovered_fd) == 0);
    close(recovered_fd);
    PosixRomDiagnosticSpool recover_unpublished(directory, 900);
    assert(recover_unpublished.Initialize());
    assert(access(recovered_temp.c_str(), F_OK) != 0);
    assert(recover_unpublished.ReadAll(&records));
    bool found_recovered = false;
    for (const auto& record : records)
        if (record.record_id == recovered.record_id) found_recovered = true;
    assert(found_recovered);

    const std::string first_path = std::string(directory) + "/boot1-start.azdr";
    const std::string second_path = std::string(directory) + "/boot1-complete.azdr";
    const std::string third_path = std::string(directory) + "/boot1-failure.azdr";

    // Simulate a crash after no-replace link publication but before temp unlink.
    const std::string published_temp = std::string(directory) + "/.azdr-tmp-boot1-failure";
    assert(link(third_path.c_str(), published_temp.c_str()) == 0);
    PosixRomDiagnosticSpool after_publish_crash(directory, 900);
    assert(after_publish_crash.Initialize());
    assert(access(published_temp.c_str(), F_OK) != 0);
    struct stat published_stat{};
    assert(stat(third_path.c_str(), &published_stat) == 0 && published_stat.st_nlink == 1);


    // Retention may remove ordinary capture records, but never a boot lifecycle marker.
    char marker_path[] = "/tmp/adamz-rom-spool-markers-XXXXXX";
    char* marker_directory = mkdtemp(marker_path);
    assert(marker_directory != nullptr && chmod(marker_directory, 0700) == 0);
    PosixRomDiagnosticSpool marker_spool(marker_directory, 500);
    assert(marker_spool.Initialize());
    RomDiagnosticRecord marker = first;
    marker.record_id = "marker-boot-start";
    marker.boot_session_id = "marker-session";
    marker.sequence = 1;
    marker.type = RomDiagnosticRecordType::kBootStart;
    marker.payload = {'s'};
    assert(marker_spool.Append(marker));
    RomDiagnosticRecord ordinary = marker;
    ordinary.record_id = "ordinary-log";
    ordinary.sequence = 2;
    ordinary.type = RomDiagnosticRecordType::kLogSnapshot;
    ordinary.timestamp_unix_ms += 1000;
    ordinary.payload.assign(350, 'x');
    assert(!marker_spool.Append(ordinary));
    std::vector<RomDiagnosticRecord> marker_records;
    assert(marker_spool.ReadAll(&marker_records));
    assert(marker_records.size() == 1);
    assert(marker_records.front().record_id == marker.record_id);
    assert(unlink((std::string(marker_directory) + "/marker-boot-start.azdr").c_str()) == 0);
    assert(unlink((std::string(marker_directory) + "/.adamz-rom-spool.lock").c_str()) == 0);
    assert(rmdir(marker_directory) == 0);

    // An untrusted symlink with a valid-looking record filename fails closed.
    const std::string symlink_path = std::string(directory) + "/forged.azdr";
    assert(symlink("/etc/passwd", symlink_path.c_str()) == 0);
    assert(!spool.ReadAll(&records));
    assert(records.empty());
    assert(unlink(symlink_path.c_str()) == 0);

    // The writer never follows a directory path that is itself a symlink.
    const std::string alias = std::string(directory) + "-alias";
    assert(symlink(directory, alias.c_str()) == 0);
    PosixRomDiagnosticSpool symlink_spool(alias);
    assert(!symlink_spool.Initialize());
    assert(unlink(alias.c_str()) == 0);

    const std::string hardlink_path = std::string(directory) + "/hardlink.azdr";
    assert(link(third_path.c_str(), hardlink_path.c_str()) == 0);
    assert(!spool.ReadAll(&records));
    assert(records.empty());
    assert(unlink(hardlink_path.c_str()) == 0);

    // Shared retention with an unmounted archive still enforces the local
    // 2 MiB bound; with an accessible but untrusted archive it fails closed.
    PosixRomDiagnosticSpool unmounted(directory, 900);
    assert(unmounted.ConfigureSharedRetention(
        "/nonexistent/adamz-recovery-archive", geteuid()));
    assert(unmounted.Initialize());
    RomDiagnosticRecord local = first;
    local.record_id = "local-retention-record";
    local.sequence = 5;
    assert(unmounted.Append(local));
    assert(unlink((std::string(directory) + "/local-retention-record.azdr").c_str()) == 0);

    char bad_archive[] = "/tmp/adamz-bad-archive-XXXXXX";
    char* bad_archive_dir = mkdtemp(bad_archive);
    assert(bad_archive_dir != nullptr && chmod(bad_archive_dir, 0700) == 0);
    PosixRomDiagnosticSpool blocked(directory, 900);
    assert(blocked.ConfigureSharedRetention(bad_archive_dir, geteuid()));
    assert(!blocked.Initialize());
    assert(rmdir(bad_archive_dir) == 0);

    if (access(first_path.c_str(), F_OK) == 0) assert(unlink(first_path.c_str()) == 0);
    if (access(second_path.c_str(), F_OK) == 0) assert(unlink(second_path.c_str()) == 0);
    if (access(third_path.c_str(), F_OK) == 0) assert(unlink(third_path.c_str()) == 0);
    const std::string recovered_path = std::string(directory) + "/boot1-recovered.azdr";
    if (access(recovered_path.c_str(), F_OK) == 0) assert(unlink(recovered_path.c_str()) == 0);
    const std::string lock_path = std::string(directory) + "/.adamz-rom-spool.lock";
    assert(unlink(lock_path.c_str()) == 0);
    assert(rmdir(directory) == 0);
    return 0;
}
