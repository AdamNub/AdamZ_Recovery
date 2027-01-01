#include "adamz/diagnostics/posix_rom_diagnostic_spool.h"

#include <cassert>
#include <cstdio>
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

    PosixRomDiagnosticSpool spool(directory);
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

    std::vector<RomDiagnosticRecord> records;
    assert(spool.ReadAll(&records));
    assert(records.size() == 2);

    // An untrusted symlink with a valid-looking record filename fails closed.
    const std::string link = std::string(directory) + "/forged.azdr";
    assert(symlink("/etc/passwd", link.c_str()) == 0);
    assert(!spool.ReadAll(&records));
    assert(records.empty());
    assert(unlink(link.c_str()) == 0);

    // The writer never follows a directory path that is itself a symlink.
    const std::string alias = std::string(directory) + "-alias";
    assert(symlink(directory, alias.c_str()) == 0);
    PosixRomDiagnosticSpool symlink_spool(alias);
    assert(!symlink_spool.Initialize());
    assert(unlink(alias.c_str()) == 0);

    const std::string first_path = std::string(directory) + "/boot1-start.azdr";
    const std::string hardlink_path = std::string(directory) + "/hardlink.azdr";
    assert(link(first_path.c_str(), hardlink_path.c_str()) == 0);
    assert(!spool.ReadAll(&records));
    assert(records.empty());
    assert(unlink(hardlink_path.c_str()) == 0);

    assert(unlink(first_path.c_str()) == 0);
    const std::string second_path = std::string(directory) + "/boot1-complete.azdr";
    assert(unlink(second_path.c_str()) == 0);
    const std::string lock_path = std::string(directory) + "/.adamz-rom-spool.lock";
    assert(unlink(lock_path.c_str()) == 0);
    assert(rmdir(directory) == 0);
    return 0;
}
