#include "adamz/diagnostics/posix_rom_diagnostic_archive_reader.h"
#include "adamz/diagnostics/posix_rom_diagnostic_archive_sink.h"
#include "adamz/diagnostics/posix_boot_diagnostics_store.h"

#include <cassert>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <cerrno>
#include <unistd.h>

int main() {
    using namespace adamz::diagnostics;
    char path[] = "/tmp/adamz-rom-archive-reader-XXXXXX";
    char* directory = mkdtemp(path);
    assert(directory != nullptr);
    assert(chmod(directory, 0700) == 0);
    {
        PosixBootDiagnosticsStore store(directory);
        assert(store.Initialize());
        PosixRomDiagnosticArchiveSink sink(directory);
        RomDiagnosticRecord first;
        first.type = RomDiagnosticRecordType::kBootFailure;
        first.record_id = "reader-record-1";
        first.timestamp_unix_ms = 1700000000000ULL;
        first.monotonic_elapsed_ms = 1000;
        first.rom_install_id = "install-a";
        first.rom_fingerprint = "device/build-a";
        first.boot_session_id = "session-a";
        first.sequence = 1;
        first.source = "init";
        first.payload = {'b','o','o','t',' ','f','a','i','l'};
        assert(sink.Commit(first));

        RomDiagnosticRecord second = first;
        second.record_id = "reader-record-2";
        second.type = RomDiagnosticRecordType::kTombstone;
        second.timestamp_unix_ms += 1000;
        second.sequence = 2;
        second.source = "tombstone";
        second.payload = {'c','r','a','s','h'};
        assert(sink.Commit(second));

        PosixRomDiagnosticArchiveReader reader(directory);
        RomDiagnosticArchiveQuery query;
        query.rom_install_id = "install-a";
        query.text = "BOOT FAIL";
        std::vector<RomDiagnosticRecord> results;
        assert(reader.Query(query, &results));
        assert(results.size() == 1);
        assert(results[0].record_id == "reader-record-1");
        assert(results[0].payload.size() == 9);

        query = {};
        query.filter_type = true;
        query.type = RomDiagnosticRecordType::kTombstone;
        assert(reader.Query(query, &results));
        assert(results.size() == 1 && results[0].record_id == "reader-record-2");

        query = {};
        query.boot_session_id = "missing";
        assert(reader.Query(query, &results));
        assert(results.empty());

        assert(symlink("reader-record-1.azdr", (std::string(directory) + "/malicious.azdr").c_str()) == 0);
        query = {};
        assert(!reader.Query(query, &results));
        assert(results.empty());
        assert(unlink((std::string(directory) + "/malicious.azdr").c_str()) == 0);

        query = {};
        query.after_timestamp_unix_ms = 1700000001001ULL;
        query.before_timestamp_unix_ms = 1700000000000ULL;
        assert(!reader.Query(query, &results));
        assert(results.empty());
    }
    (void)unlink((std::string(directory) + "/reader-record-1.azdr").c_str());
    (void)unlink((std::string(directory) + "/reader-record-2.azdr").c_str());
    (void)unlink((std::string(directory) + "/boot-diagnostics.bin").c_str());
    (void)unlink((std::string(directory) + "/boot-diagnostics.lock").c_str());
    assert(rmdir(directory) == 0);
    return 0;
}
