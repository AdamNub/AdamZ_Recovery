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

    // Rolling retention remains bounded and evicts only oldest whole records.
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
        for (; sequence<1203; ++sequence) {
            e.sequence=sequence;
            e.timestamp_unix_seconds=1700001000+sequence;
            assert(bounded.Append(e));
        }
        struct stat bounded_stat{};
        assert(stat(active_path.c_str(), &bounded_stat)==0);
        assert(bounded_stat.st_size <= 64 * 1024 && bounded_stat.st_size > 0);
        std::vector<adamz::diagnostics::BootDiagnosticEvent> retained;
        assert(bounded.ReadRecent(1000, &retained));
        assert(!retained.empty());
        assert(retained.front().sequence > 1);
        assert(retained.back().sequence == sequence - 1);
        for (std::size_t i=1; i<retained.size(); ++i)
            assert(retained[i].sequence == retained[i-1].sequence + 1);
    }
    // Migrate an existing 4 MiB-era journal into the new 2 MiB allocation.
    {
        char legacy_template[]="/tmp/adamz-diag-legacy-XXXXXX";
        char* legacy_dir=mkdtemp(legacy_template);
        assert(legacy_dir!=nullptr && chmod(legacy_dir,0700)==0);
        std::string legacy_file=std::string(legacy_dir)+"/boot-diagnostics.bin";
        int source_fd=open(active_path.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
        assert(source_fd>=0);
        std::uint8_t header[8]{};
        assert(pread(source_fd,header,sizeof(header),0)==static_cast<ssize_t>(sizeof(header)));
        const std::uint32_t payload=static_cast<std::uint32_t>(header[4]) |
            (static_cast<std::uint32_t>(header[5])<<8) |
            (static_cast<std::uint32_t>(header[6])<<16) |
            (static_cast<std::uint32_t>(header[7])<<24);
        const std::size_t frame_size=12U+payload;
        std::vector<std::uint8_t> frame(frame_size);
        assert(pread(source_fd,frame.data(),frame.size(),0)==static_cast<ssize_t>(frame.size()));
        close(source_fd);
        int legacy_fd=open(legacy_file.c_str(),O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC,0600);
        assert(legacy_fd>=0);
        std::uint64_t legacy_size=0;
        while(legacy_size<=2ULL*1024ULL*1024ULL+frame.size()) {
            assert(write(legacy_fd,frame.data(),frame.size())==static_cast<ssize_t>(frame.size()));
            legacy_size+=frame.size();
        }
        assert(fdatasync(legacy_fd)==0 && close(legacy_fd)==0);
        adamz::diagnostics::PosixBootDiagnosticsStore migrated(legacy_dir);
        assert(migrated.Initialize());
        struct stat migrated_stat{};
        assert(stat(legacy_file.c_str(),&migrated_stat)==0);
        assert(migrated_stat.st_size<=2*1024*1024);
        std::vector<adamz::diagnostics::BootDiagnosticEvent> migrated_events;
        assert(migrated.ReadRecent(1000,&migrated_events));
        assert(migrated_events.size()==1000);
        assert(unlink(legacy_file.c_str())==0);
        std::string legacy_lock=std::string(legacy_dir)+"/boot-diagnostics.lock";
        assert(unlink(legacy_lock.c_str())==0);
        assert(rmdir(legacy_dir)==0);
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
