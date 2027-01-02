#include "adamz/diagnostics/posix_rom_diagnostic_archive_sink.h"
#include "adamz/diagnostics/posix_boot_diagnostics_store.h"

#include <cassert>
#include <cstdlib>
#include <fcntl.h>
#include <vector>
#include <string>
#include <sys/stat.h>
#include <sys/file.h>
#include <unistd.h>

int main() {
    using namespace adamz::diagnostics;
    char path[] = "/tmp/adamz-rom-archive-XXXXXX";
    char* directory = mkdtemp(path);
    assert(directory != nullptr);
    assert(chmod(directory, 0700) == 0);

    PosixBootDiagnosticsStore archive_store(directory);
    assert(archive_store.Initialize());

    RomDiagnosticRecord record;
    record.type = RomDiagnosticRecordType::kBootFailure;
    record.record_id = "boot-session-1-failure";
    record.timestamp_unix_ms = 1700000000000ULL;
    record.monotonic_elapsed_ms = 5678;
    record.rom_install_id = "install-1";
    record.rom_fingerprint = "test/device:15/BUILD/userdebug";
    record.boot_session_id = "boot-session-1";
    record.sequence = 1;
    record.source = "init";
    record.payload = {'f', 'a', 'i', 'l', 'u', 'r', 'e'};

    PosixRomDiagnosticArchiveSink sink(directory);
    std::vector<std::uint8_t> encoded;
    assert(RomDiagnosticRecordCodec::Encode(record, &encoded));

    // Simulate a crash after the temporary record was fully synced but before
    // it was linked to its final name. Retry must publish the complete record.
    const std::string temp_path = std::string(directory) +
        "/.rom-import-tmp-" + record.record_id;
    int temp_fd = open(temp_path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    assert(temp_fd >= 0);
    std::size_t written = 0;
    while (written < encoded.size()) {
        const ssize_t count = write(temp_fd, encoded.data() + written,
                                    encoded.size() - written);
        assert(count > 0);
        written += static_cast<std::size_t>(count);
    }
    assert(fdatasync(temp_fd) == 0);
    close(temp_fd);
    assert(sink.Commit(record));
    assert(access(temp_path.c_str(), F_OK) != 0);
    assert(sink.Commit(record));
    // Simulate a crash after linkat published the final name but before
    // unlinkat removed the temporary hard link. Retry must reconcile it.
    RomDiagnosticRecord linked = record;
    linked.record_id = "boot-session-1-linked";
    linked.sequence = 2;
    std::vector<std::uint8_t> linked_bytes;
    assert(RomDiagnosticRecordCodec::Encode(linked, &linked_bytes));
    const std::string linked_temp = std::string(directory) +
        "/.rom-import-tmp-" + linked.record_id;
    const std::string linked_final = std::string(directory) +
        "/" + linked.record_id + ".azdr";
    int linked_fd = open(linked_temp.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    assert(linked_fd >= 0);
    written = 0;
    while (written < linked_bytes.size()) {
        const ssize_t count = write(linked_fd, linked_bytes.data() + written,
                                    linked_bytes.size() - written);
        assert(count > 0);
        written += static_cast<std::size_t>(count);
    }
    assert(fdatasync(linked_fd) == 0);
    close(linked_fd);
    assert(link(linked_temp.c_str(), linked_final.c_str()) == 0);
    assert(sink.Commit(linked));
    assert(access(linked_temp.c_str(), F_OK) != 0);
    assert(unlink(linked_final.c_str()) == 0);

    // Identical retry is idempotent and must not duplicate or rewrite data.
    assert(sink.Commit(record));

    const std::string path_record = std::string(directory) + "/" +
                                    record.record_id + ".azdr";
    struct stat before{}, after{};
    assert(stat(path_record.c_str(), &before) == 0);
    assert(before.st_size > 0);

    RomDiagnosticRecord conflict = record;
    conflict.payload = {'d', 'i', 'f', 'f'};
    assert(!sink.Commit(conflict));
    assert(stat(path_record.c_str(), &after) == 0);
    assert(before.st_ino == after.st_ino && before.st_size == after.st_size);

    const int fd = open(path_record.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    assert(fd >= 0);
    std::vector<std::uint8_t> readback(encoded.size());
    std::size_t offset = 0;
    while (offset < readback.size()) {
        const ssize_t count = read(fd, readback.data() + offset, readback.size() - offset);
        assert(count > 0);
        offset += static_cast<std::size_t>(count);
    }
    close(fd);
    assert(readback == encoded);

    assert(unlink(path_record.c_str()) == 0);

    // Production import uses the global reservation while the importer holds
    // the spool lock, then the sink acquires the archive lock second.
    char spool_path[] = "/tmp/adamz-rom-archive-spool-XXXXXX";
    char* spool_directory = mkdtemp(spool_path);
    assert(spool_directory != nullptr && chmod(spool_directory, 0700) == 0);
    const std::string spool_lock_path = std::string(spool_directory) +
        "/.adamz-rom-spool.lock";
    int spool_lock_fd = open(spool_lock_path.c_str(),
        O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    assert(spool_lock_fd >= 0);
    RomDiagnosticRecord source_record = record;
    source_record.type = RomDiagnosticRecordType::kLogSnapshot;
    source_record.record_id = "global-source-record";
    source_record.timestamp_unix_ms = 1600000000000ULL;
    source_record.sequence = 3;
    std::vector<std::uint8_t> source_encoded;
    assert(RomDiagnosticRecordCodec::Encode(source_record, &source_encoded));
    const std::string source_path = std::string(spool_directory) +
        "/" + source_record.record_id + ".azdr";
    int source_fd = open(source_path.c_str(),
        O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    assert(source_fd >= 0);
    written = 0;
    while (written < source_encoded.size()) {
        const ssize_t count = write(source_fd, source_encoded.data() + written,
                                    source_encoded.size() - written);
        assert(count > 0);
        written += static_cast<std::size_t>(count);
    }
    assert(fdatasync(source_fd) == 0);
    close(source_fd);
    assert(flock(spool_lock_fd, LOCK_EX) == 0);
    PosixRomDiagnosticArchiveSink global_sink(directory, spool_directory, geteuid());
    assert(global_sink.Commit(source_record));
    assert(access(source_path.c_str(), F_OK) == 0);
    assert(access((std::string(directory) + "/" +
                   source_record.record_id + ".azdr").c_str(), F_OK) == 0);
    assert(unlink(source_path.c_str()) == 0);
    assert(unlink((std::string(directory) + "/" +
                   source_record.record_id + ".azdr").c_str()) == 0);
    assert(flock(spool_lock_fd, LOCK_UN) == 0);
    close(spool_lock_fd);
    assert(unlink(spool_lock_path.c_str()) == 0);
    assert(rmdir(spool_directory) == 0);

    assert(unlink((std::string(directory) + "/boot-diagnostics.bin").c_str()) == 0);
    assert(unlink((std::string(directory) + "/boot-diagnostics.lock").c_str()) == 0);
    assert(rmdir(directory) == 0);
    return 0;
}
