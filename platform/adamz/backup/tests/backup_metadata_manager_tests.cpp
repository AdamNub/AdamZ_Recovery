#include "adamz/backup/backup_metadata_manager.h"

#include <cstdlib>
#include <iostream>

using namespace adamz::backup;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

BackupManifestRecord MakeRec(const std::string& id, std::uint64_t ts,
                             const std::string& hw, bool verified) {
    BackupManifestRecord r;
    r.backup_id = id;
    r.created_at_unix_seconds = ts;
    r.hardware_id = hw;
    r.destination_reference = "vault-local";
    r.total_bytes = 64ULL * 1024ULL * 1024ULL;
    r.sha256 = std::string(64, 'c');
    r.integrity_verified = verified;
    r.partitions = {"boot", "vendor_boot"};
    r.note = "Pre-OTA snapshot";
    return r;
}

}  // namespace

int main() {
    BackupMetadataManager manager(3);
    Check(manager.Register(MakeRec("b1", 100, "acme/a", false)).ok(), "register b1");
    Check(!manager.Register(MakeRec("b1", 101, "acme/a", true)).ok(), "duplicate id rejected");
    Check(manager.Register(MakeRec("b2", 200, "acme/b", true)).ok(), "register b2");
    Check(manager.MarkIntegrityVerified("b1", true).ok(), "mark b1 verified");
    Check(manager.Get("b1").value().integrity_verified, "b1 verified flag updated");

    BackupMetadataFilter f;
    f.hardware_id = "acme/a";
    f.integrity_verified = true;
    auto q = manager.Query(f);
    Check(q.ok() && q.value().size() == 1 && q.value()[0].backup_id == "b1", "filter matches b1");

    Check(manager.Register(MakeRec("b3", 300, "acme/a", false)).ok(), "register b3");
    Check(manager.Register(MakeRec("b4", 400, "acme/a", true)).ok(), "register b4 evicts oldest");
    Check(manager.Size() == 3 && !manager.Get("b1").ok(), "oldest metadata evicted");
    Check(manager.Remove("b2").ok() && manager.Size() == 2, "remove metadata entry");

    auto bad = MakeRec("../escape", 500, "acme/a", false);
    Check(!manager.Register(bad).ok(), "unsafe backup ID rejected");

    std::cout << "All backup metadata manager tests passed\n";
    return 0;
}
