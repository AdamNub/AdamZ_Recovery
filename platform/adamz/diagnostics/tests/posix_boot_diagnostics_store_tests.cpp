#include "adamz/diagnostics/posix_boot_diagnostics_store.h"

#include <cassert>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>

int main() {
    char path[]="/tmp/adamz-diag-test-XXXXXX";
    char* dir=mkdtemp(path);
    assert(dir!=nullptr);
    assert(chmod(dir,0700)==0);
    {
        adamz::diagnostics::PosixBootDiagnosticsStore store(dir);
        assert(store.Initialize());
        adamz::diagnostics::BootDiagnosticEvent e;
        e.sequence=1; e.timestamp_unix_seconds=1700000000;
        e.boot_session_id="boot-test"; e.severity=adamz::diagnostics::DiagnosticSeverity::kCritical;
        e.source=adamz::diagnostics::DiagnosticSource::kPstore;
        e.code="PSTORE_CAPTURED"; e.summary="Previous boot panic captured";
        assert(store.Append(e));
    }
    // Simulate power loss after only part of the next record header reached disk.
    const std::string active_path = std::string(dir) + "/boot-diagnostics.bin";
    int torn_fd = open(active_path.c_str(), O_WRONLY | O_APPEND);
    assert(torn_fd >= 0);
    const char torn_bytes[] = {'A', 'Z', 'B', 'D', 0x08, 0x00};
    assert(write(torn_fd, torn_bytes, sizeof(torn_bytes)) ==
           static_cast<ssize_t>(sizeof(torn_bytes)));
    assert(close(torn_fd) == 0);
    {
        adamz::diagnostics::PosixBootDiagnosticsStore reopened(dir);
        assert(reopened.Initialize());
        adamz::diagnostics::BootDiagnosticEvent e;
        e.sequence=2; e.timestamp_unix_seconds=1700000001;
        e.boot_session_id="boot-test"; e.severity=adamz::diagnostics::DiagnosticSeverity::kError;
        e.source=adamz::diagnostics::DiagnosticSource::kKernel;
        e.code="KERNEL_ERROR"; e.summary="Kernel diagnostic event";
        assert(reopened.Append(e));
        std::vector<adamz::diagnostics::BootDiagnosticEvent> recent;
        assert(reopened.ReadRecent(10, &recent));
        assert(recent.size() == 2);
        assert(recent[0].sequence == 1);
        assert(recent[0].code == "PSTORE_CAPTURED");
        assert(recent[1].sequence == 2);
        assert(recent[1].summary == "Kernel diagnostic event");
        assert(reopened.ReadRecent(1, &recent));
        assert(recent.size() == 1 && recent[0].sequence == 2);
    }
    // Preserve the original first committed frame byte-for-byte. ReadRecent is
    // intentionally bounded to the newest 1000 events, so it cannot be used to
    // assert that the oldest event is still in the file after capacity is reached.
    int prefix_fd = open(active_path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    assert(prefix_fd >= 0);
    char original_prefix[64]{};
    assert(pread(prefix_fd, original_prefix, sizeof(original_prefix), 0) ==
           static_cast<ssize_t>(sizeof(original_prefix)));
    close(prefix_fd);

    // Fill the bounded store. Once full, appends must fail closed without
    // rotating, unlinking, or replacing any previously committed record.
    {
        adamz::diagnostics::PosixBootDiagnosticsStore bounded(dir, 64 * 1024);
        assert(bounded.Initialize());
        adamz::diagnostics::BootDiagnosticEvent e;
        e.boot_session_id="boot-capacity";
        e.severity=adamz::diagnostics::DiagnosticSeverity::kWarning;
        e.source=adamz::diagnostics::DiagnosticSource::kOther;
        e.code="CAPACITY_TEST";
        e.summary=std::string(480, 'x');
        std::uint64_t sequence=3;
        bool reached_capacity=false;
        for (; sequence<20000; ++sequence) {
            e.sequence=sequence;
            e.timestamp_unix_seconds=1700001000+sequence;
            if (!bounded.Append(e)) { reached_capacity=true; break; }
        }
        assert(reached_capacity);
        struct stat before{};
        assert(stat(active_path.c_str(), &before)==0);
        assert(before.st_size <= 64 * 1024);
        assert(before.st_size > 0);
        std::string rotated_path=std::string(dir)+"/boot-diagnostics.1.bin";
        assert(access(rotated_path.c_str(), F_OK)!=0);
        std::vector<adamz::diagnostics::BootDiagnosticEvent> preserved;
        assert(bounded.ReadRecent(1000, &preserved));
        assert(preserved.size() == 1000);
        assert(preserved.back().sequence == sequence - 1);
        int verify_fd = open(active_path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        assert(verify_fd >= 0);
        char current_prefix[64]{};
        assert(pread(verify_fd, current_prefix, sizeof(current_prefix), 0) ==
               static_cast<ssize_t>(sizeof(current_prefix)));
        close(verify_fd);
        assert(std::string(original_prefix, sizeof(original_prefix)) ==
               std::string(current_prefix, sizeof(current_prefix)));
    }
    struct stat st{};
    std::string file=std::string(dir)+"/boot-diagnostics.bin";
    assert(stat(file.c_str(),&st)==0);
    assert(S_ISREG(st.st_mode));
    assert((st.st_mode&0077)==0);
    assert(st.st_size>0);
    assert(unlink(file.c_str())==0);
    std::string lock=std::string(dir)+"/boot-diagnostics.lock";
    assert(unlink(lock.c_str())==0);
    assert(rmdir(dir)==0);
    return 0;
}
