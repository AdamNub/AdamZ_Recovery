#include "adamz/diagnostics/posix_pstore_collector.h"

#include <cassert>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <cstring>

namespace {
void WriteFile(const std::string& path, const std::string& value) {
    int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(fd >= 0);
    const ssize_t n = write(fd, value.data(), value.size());
    assert(n == static_cast<ssize_t>(value.size()));
    assert(close(fd) == 0);
}
}

int main() {
    char source_template[] = "/tmp/adamz-pstore-source-XXXXXX";
    char destination_template[] = "/tmp/adamz-pstore-dest-XXXXXX";
    char* source = mkdtemp(source_template);
    char* destination = mkdtemp(destination_template);
    assert(source != nullptr && destination != nullptr);
    assert(chmod(source, 0700) == 0);
    assert(chmod(destination, 0700) == 0);

    WriteFile(std::string(source) + "/dmesg-ramoops-0",
              "previous kernel panic record");
    WriteFile(std::string(source) + "/console-ramoops-0",
              "previous console output");
    WriteFile(std::string(source) + "/unrelated-file", "must not copy");
    const std::string large_path = std::string(source) + "/ftrace-ramoops-0";
    int large_fd = open(large_path.c_str(), O_WRONLY | O_CREAT, 0600);
    assert(large_fd >= 0);
    assert(ftruncate(large_fd, 600 * 1024) == 0);
    assert(close(large_fd) == 0);
    assert(symlink("dmesg-ramoops-0",
                   (std::string(source) + "/pmsg-ramoops-link").c_str()) == 0);

    // A crash-left private temporary snapshot is unpublished and is
    // safely removed during the next capture reconciliation.
    const std::string stale_temp = std::string(destination) + "/.pstore-tmp-999-0";
    WriteFile(stale_temp, "incomplete unpublished snapshot");
    const std::string recovered_payload = "crash-recovered";
    const std::string recovered_temp = std::string(destination) +
        "/.pstore-tmp-1700000001-0-dmesg-ramoops-previous-" +
        std::to_string(recovered_payload.size());
    WriteFile(recovered_temp, recovered_payload);

    // Simulate a crash after publishing the final hard link but before
    // unlinking the temporary name. Startup reconciliation must retire only
    // the temporary link and preserve the complete final snapshot.
    const std::string linked_payload = "published-before-crash";
    const std::string linked_temp = std::string(destination) +
        "/.pstore-tmp-1700000002-1-dmesg-ramoops-crash-" +
        std::to_string(linked_payload.size());
    const std::string linked_final = std::string(destination) +
        "/pstore-1700000002-dmesg-ramoops-crash.log";
    WriteFile(linked_temp, linked_payload);
    assert(link(linked_temp.c_str(), linked_final.c_str()) == 0);

    adamz::diagnostics::PosixPstoreCollector collector(source, destination);
    const auto report = collector.Capture(1700001234);
    assert(access(stale_temp.c_str(), F_OK) != 0);
    const std::string recovered_final = std::string(destination) +
        "/pstore-1700000001-dmesg-ramoops-previous.log";
    struct stat recovered_stat{};
    assert(stat(recovered_final.c_str(), &recovered_stat) == 0 &&
           S_ISREG(recovered_stat.st_mode) &&
           static_cast<std::uint64_t>(recovered_stat.st_size) == recovered_payload.size());
    assert(access(recovered_temp.c_str(), F_OK) != 0);
    assert(access(linked_temp.c_str(), F_OK) != 0);
    struct stat linked_stat{};
    assert(lstat(linked_final.c_str(), &linked_stat) == 0 &&
           S_ISREG(linked_stat.st_mode) && linked_stat.st_nlink == 1 &&
           static_cast<std::uint64_t>(linked_stat.st_size) == linked_payload.size());
    assert(report.source_available);
    assert(report.destination_available);
    assert(report.files_seen == 4);
    assert(report.files_preserved == 2);
    assert(report.files_skipped == 2);
    assert(report.files_truncated == 0);
    assert(report.bytes_preserved > 0);

    const std::string first = std::string(destination) +
        "/pstore-1700001234-dmesg-ramoops-0.log";
    const std::string second = std::string(destination) +
        "/pstore-1700001234-console-ramoops-0.log";
    struct stat st{};
    assert(stat(first.c_str(), &st) == 0 && S_ISREG(st.st_mode));
    assert((st.st_mode & 0077) == 0);
    assert(stat(second.c_str(), &st) == 0 && S_ISREG(st.st_mode));
    const std::string large_snapshot = std::string(destination) +
        "/pstore-1700001234-ftrace-ramoops-0.log";
    // Oversized source records are skipped whole, never archived partially.
    assert(access(large_snapshot.c_str(), F_OK) != 0);
    assert(access((std::string(source) + "/dmesg-ramoops-0").c_str(), F_OK) == 0);

    // Repeated captures share a bounded archive budget. Oldest complete
    // snapshots are evicted while source pstore records remain untouched.
    for (std::uint64_t stamp=1700001235; stamp<1700001242; ++stamp)
        (void)collector.Capture(stamp);
    DIR* archive = opendir(destination);
    assert(archive != nullptr);
    std::uint64_t archive_bytes = 0;
    for (;;) {
        dirent* entry = readdir(archive);
        if (entry == nullptr) break;
        if (std::strncmp(entry->d_name, "pstore-", 7) != 0) continue;
        struct stat archived{};
        const std::string archived_path = std::string(destination) + "/" + entry->d_name;
        assert(lstat(archived_path.c_str(), &archived) == 0);
        assert(S_ISREG(archived.st_mode) && archived.st_nlink == 1);
        archive_bytes += static_cast<std::uint64_t>(archived.st_size);
    }
    closedir(archive);
    assert(archive_bytes <= 2ULL * 1024ULL * 1024ULL);

    // A second capture cannot overwrite a snapshot with the same identity.
    const auto repeated = collector.Capture(1700001234);
    assert(repeated.files_preserved == 0);
    assert(repeated.files_skipped == 4);

    // An unrecognized second hard link must fail closed; cleanup must not
    // unlink the only known temporary name while another link is unidentified.
    const std::string mismatch_payload = "unrecognized-link";
    const std::string mismatch_temp = std::string(destination) +
        "/.pstore-tmp-1700000003-2-dmesg-ramoops-mismatch-" +
        std::to_string(mismatch_payload.size());
    const std::string mismatch_alias = std::string(destination) + "/unexpected-pstore-link";
    const std::string mismatch_final = std::string(destination) +
        "/pstore-1700000003-dmesg-ramoops-mismatch.log";
    WriteFile(mismatch_temp, mismatch_payload);
    WriteFile(mismatch_final, "different-inode");
    assert(link(mismatch_temp.c_str(), mismatch_alias.c_str()) == 0);
    const auto mismatch = collector.Capture(1700001242);
    assert(mismatch.destination_available && !mismatch.source_available);
    assert(access(mismatch_temp.c_str(), F_OK) == 0 &&
           access(mismatch_alias.c_str(), F_OK) == 0 &&
           access(mismatch_final.c_str(), F_OK) == 0);
    assert(unlink(mismatch_temp.c_str()) == 0);
    assert(unlink(mismatch_alias.c_str()) == 0);
    assert(unlink(mismatch_final.c_str()) == 0);

    DIR* cleanup_archive = opendir(destination);
    assert(cleanup_archive != nullptr);
    for (;;) {
        dirent* entry = readdir(cleanup_archive);
        if (entry == nullptr) break;
        if (std::strncmp(entry->d_name, "pstore-", 7) != 0) continue;
        assert(unlink((std::string(destination) + "/" + entry->d_name).c_str()) == 0);
    }
    closedir(cleanup_archive);
    assert(unlink((std::string(destination) + "/boot-diagnostics.lock").c_str()) == 0);
    unlink((std::string(source) + "/dmesg-ramoops-0").c_str());
    unlink((std::string(source) + "/console-ramoops-0").c_str());
    unlink((std::string(source) + "/unrelated-file").c_str());
    unlink(large_path.c_str());
    unlink((std::string(source) + "/pmsg-ramoops-link").c_str());
    assert(rmdir(source) == 0);
    assert(rmdir(destination) == 0);
    return 0;
}
