#include "adamz/diagnostics/posix_rom_diagnostic_importer.h"
#include "adamz/diagnostics/posix_rom_diagnostic_spool.h"

#include <cassert>
#include <cstdlib>
#include <map>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {
class Sink final : public adamz::diagnostics::IRomDiagnosticImportSink {
public:
    bool fail{false};
    std::map<std::string, adamz::diagnostics::RomDiagnosticRecord> records;

    bool Commit(const adamz::diagnostics::RomDiagnosticRecord& record) override {
        if (fail) return false;
        const auto found = records.find(record.record_id);
        if (found != records.end()) return found->second.payload == record.payload;
        records.emplace(record.record_id, record);
        return true;
    }
};
}

int main() {
    using namespace adamz::diagnostics;
    char path[] = "/tmp/adamz-rom-import-XXXXXX";
    char* directory = mkdtemp(path);
    assert(directory != nullptr);
    assert(chmod(directory, 0700) == 0);

    PosixRomDiagnosticSpool spool(directory);
    assert(spool.Initialize());
    RomDiagnosticRecord record;
    record.type = RomDiagnosticRecordType::kBootFailure;
    record.record_id = "boot-session-1-failure";
    record.timestamp_unix_ms = 1700000000000ULL;
    record.monotonic_elapsed_ms = 1234;
    record.rom_install_id = "install-1";
    record.rom_fingerprint = "test/device:15/BUILD/userdebug";
    record.boot_session_id = "boot-session-1";
    record.sequence = 1;
    record.source = "init";
    record.payload = {'b', 'o', 'o', 't', '-', 'f', 'a', 'i', 'l'};
    assert(spool.Append(record));

    Sink sink;
    sink.fail = true;
    PosixRomDiagnosticImporter importer(directory, geteuid(), sink);
    RomDiagnosticImportResult result;
    assert(!importer.ImportAvailable(&result));
    assert(result.remaining == 1);
    assert(sink.records.empty());
    const std::string source = std::string(directory) + "/" + record.record_id + ".azdr";
    assert(access(source.c_str(), F_OK) == 0);

    sink.fail = false;
    assert(importer.ImportAvailable(&result));
    assert(result.imported == 1);
    assert(result.remaining == 0);
    assert(sink.records.size() == 1);
    assert(sink.records.begin()->second.payload == record.payload);
    assert(access(source.c_str(), F_OK) != 0);

    // A filename-shaped symlink is untrusted input and must never be followed.
    const std::string forged = std::string(directory) + "/forged.azdr";
    assert(symlink("/etc/passwd", forged.c_str()) == 0);
    assert(!importer.ImportAvailable(&result));
    assert(result.imported == 0);
    assert(result.remaining == 1);
    assert(unlink(forged.c_str()) == 0);

    assert(unlink((std::string(directory) + "/.adamz-rom-spool.lock").c_str()) == 0);
    assert(rmdir(directory) == 0);
    return 0;
}
