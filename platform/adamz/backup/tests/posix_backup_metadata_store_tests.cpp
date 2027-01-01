#include "adamz/backup/posix_backup_metadata_store.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace adamz::backup;

namespace {

void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}

std::string MakeTempDir() {
    const char* tmpdir = std::getenv("TMPDIR");
    std::string base = tmpdir && *tmpdir ? tmpdir : "/tmp";
    std::string tmpl = base + "/adamz-bmeta-store-XXXXXX";
    std::vector<char> buf(tmpl.begin(), tmpl.end());
    buf.push_back('\0');
    char* created = mkdtemp(buf.data());
    Check(created != nullptr, "mkdtemp succeeded");
    return std::string(created);
}

}  // namespace

int main() {
    const std::string dir = MakeTempDir();
    const std::string path = dir + "/backup_meta.db";
    PosixBackupMetadataStore store(path);

    auto empty = store.Load();
    Check(empty.ok() && empty.value().empty(), "missing store returns empty");

    BackupManifestRecord r;
    r.backup_id = "snap-01";
    r.created_at_unix_seconds = 1700000000;
    r.hardware_id = "acme/dev";
    r.destination_reference = "vault-1";
    r.total_bytes = 4096;
    r.sha256 = std::string(64, 'e');
    r.integrity_verified = true;
    r.partitions = {"boot", "system"};
    r.note = "Clean baseline";

    Check(store.Save({r}).ok(), "save backup metadata");
    struct stat st {};
    Check(stat(path.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600, "mode 0600 enforced");

    auto loaded = store.Load();
    Check(loaded.ok() && loaded.value().size() == 1 &&
              loaded.value()[0].backup_id == "snap-01" &&
              loaded.value()[0].partitions.size() == 2 &&
              loaded.value()[0].integrity_verified,
          "backup metadata round-tripped");

    Check(!store.Save({r, r}).ok(), "duplicate backup IDs rejected");

    {
        std::ofstream tamper(path, std::ios::binary | std::ios::app);
        tamper << "BAD";
    }
    Check(!store.Load().ok(), "tampered backup metadata fails closed");

    unlink(path.c_str());
    rmdir(dir.c_str());
    std::cout << "All posix backup metadata store tests passed\n";
    return 0;
}
