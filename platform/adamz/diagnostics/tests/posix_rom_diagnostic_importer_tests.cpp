#include "adamz/diagnostics/posix_rom_diagnostic_importer.h"
#include "adamz/diagnostics/posix_rom_diagnostic_spool.h"
#include "adamz/diagnostics/posix_rom_diagnostic_archive_sink.h"

#include <cassert>
#include <cstdlib>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>

namespace {
class Sink final : public adamz::diagnostics::IRomDiagnosticImportSink {
public:
    bool fail{false};
    std::string replace_path;
    bool replace_after_commit{false};
    std::map<std::string, adamz::diagnostics::RomDiagnosticRecord> records;
    std::vector<std::string> commit_order;

    bool Commit(const adamz::diagnostics::RomDiagnosticRecord& record) override {
        if (fail) return false;
        const auto found = records.find(record.record_id);
        if (found != records.end()) return found->second.payload == record.payload;
        records.emplace(record.record_id, record);
        commit_order.push_back(record.record_id);
        if (replace_after_commit) {
            const std::string held = replace_path + ".held";
            if (rename(replace_path.c_str(), held.c_str()) != 0 ||
                symlink("/etc/passwd", replace_path.c_str()) != 0) return false;
            replace_after_commit = false;
        }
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

    // A same-UID actor can replace a directory entry while the durable
    // sink callback runs. The importer must not unlink that replacement.
    RomDiagnosticRecord raced = record;
    raced.record_id = "boot-session-2-failure";
    raced.sequence = 2;
    assert(spool.Append(raced));
    const std::string raced_path = std::string(directory) + "/" + raced.record_id + ".azdr";
    sink.replace_path = raced_path;
    sink.replace_after_commit = true;
    assert(!importer.ImportAvailable(&result));
    assert(access(raced_path.c_str(), F_OK) == 0);
    assert(access((raced_path + ".held").c_str(), F_OK) == 0);
    assert(unlink(raced_path.c_str()) == 0);
    assert(unlink((raced_path + ".held").c_str()) == 0);

    // Import chronology is based on record timestamps, not lexical filenames.
    RomDiagnosticRecord earlier = record;
    earlier.record_id = "z-earlier";
    earlier.timestamp_unix_ms = 1000;
    earlier.sequence = 3;
    RomDiagnosticRecord later = record;
    later.record_id = "a-later";
    later.timestamp_unix_ms = 2000;
    later.sequence = 4;
    assert(spool.Append(later));
    assert(spool.Append(earlier));
    sink.commit_order.clear();
    assert(importer.ImportAvailable(&result));
    assert(sink.commit_order.size() == 2);
    assert(sink.commit_order[0] == "z-earlier");
    assert(sink.commit_order[1] == "a-later");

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
