#include "adamz/backup/posix_backup_schedule_store.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace adamz::backup;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

std::string MakeTempDir() {
    const char* tmpdir = std::getenv("TMPDIR");
    std::string base = tmpdir && *tmpdir ? tmpdir : "/tmp";
    std::string tmpl = base + "/adamz-sched-store-XXXXXX";
    std::vector<char> buf(tmpl.begin(), tmpl.end());
    buf.push_back('\0');
    char* created = mkdtemp(buf.data());
    Check(created != nullptr, "mkdtemp succeeded");
    return std::string(created);
}

}  // namespace

int main() {
    const std::string dir = MakeTempDir();
    const std::string path = dir + "/schedules.db";
    const std::string link = dir + "/schedules_link.db";
    PosixBackupScheduleStore store(path);

    auto empty = store.Load();
    Check(empty.ok() && empty.value().empty(), "missing store returns empty list");

    BackupSchedulePolicy p1;
    p1.schedule_id = "daily-boot";
    p1.enabled = true;
    p1.interval_hours = 24;
    p1.min_battery_percent = 50;
    p1.require_charging = true;
    p1.require_verified_identity = true;
    p1.max_retained_backups = 7;
    p1.destination_reference = "vault-local";
    p1.partitions = {"boot", "vendor_boot"};
    p1.last_run_unix_seconds = 123456;

    Check(store.Save({p1}).ok(), "valid schedule persisted");

    struct stat st {};
    Check(stat(path.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600,
          "schedule file mode is 0600");

    auto reloaded = store.Load();
    Check(reloaded.ok() && reloaded.value().size() == 1, "reloaded one schedule");
    const auto& r = reloaded.value()[0];
    Check(r.schedule_id == "daily-boot" && r.enabled && r.interval_hours == 24 &&
              r.min_battery_percent == 50 && r.partitions.size() == 2 &&
              r.last_run_unix_seconds == 123456,
          "schedule fields round-tripped");

    // Duplicate IDs rejected.
    Check(!store.Save({p1, p1}).ok(), "duplicate schedule IDs rejected");

    // Symlink rejected.
    Check(symlink(path.c_str(), link.c_str()) == 0, "symlink created");
    Check(!PosixBackupScheduleStore(link).Load().ok(), "symlink rejected");
    unlink(link.c_str());

    // Permissive mode rejected.
    Check(chmod(path.c_str(), 0644) == 0, "chmod 0644");
    Check(!store.Load().ok(), "permissive mode rejected");
    Check(chmod(path.c_str(), 0600) == 0, "restore 0600");

    // Tampered file fails closed.
    {
        std::ofstream tamper(path, std::ios::binary | std::ios::app);
        tamper << "CORRUPT";
    }
    Check(!store.Load().ok(), "tampered schedule file fails closed");

    unlink(path.c_str());
    rmdir(dir.c_str());

    std::cout << "All posix backup schedule store tests passed\n";
    return 0;
}
