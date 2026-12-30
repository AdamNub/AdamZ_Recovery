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
    struct stat st{};
    std::string file=std::string(dir)+"/boot-diagnostics.bin";
    assert(stat(file.c_str(),&st)==0);
    assert(S_ISREG(st.st_mode));
    assert((st.st_mode&0077)==0);
    assert(st.st_size>0);
    assert(unlink(file.c_str())==0);
    std::string rotated=std::string(dir)+"/boot-diagnostics.1.bin";
    (void)unlink(rotated.c_str());
    std::string lock=std::string(dir)+"/boot-diagnostics.lock";
    assert(unlink(lock.c_str())==0);
    assert(rmdir(dir)==0);
    return 0;
}
