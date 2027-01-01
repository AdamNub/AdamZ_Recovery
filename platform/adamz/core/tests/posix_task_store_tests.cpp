#include "adamz/core/posix_task_store.h"

#include <cstdlib>
#include <iostream>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace adamz::core;

namespace {

void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}

std::string MakeTempDir() {
    const char* tmpdir = std::getenv("TMPDIR");
    std::string base = tmpdir && *tmpdir ? tmpdir : "/tmp";
    std::string tmpl = base + "/adamz-task-store-XXXXXX";
    std::vector<char> buf(tmpl.begin(), tmpl.end());
    buf.push_back('\0');
    char* created = mkdtemp(buf.data());
    Check(created != nullptr, "mkdtemp succeeded");
    return std::string(created);
}

}  // namespace

int main() {
    const std::string dir = MakeTempDir();
    const std::string path = dir + "/tasks.db";
    PosixTaskStore store(path);

    TaskManager manager;
    auto t1 = manager.Create("backup.create", "Backup boot", 10);
    Check(t1.ok() && manager.Start(t1.value().task_id, 11).ok() &&
              manager.ReportProgress(t1.value().task_id, 42, 12).ok(),
          "task running at 42%");
    Check(store.Save(manager.List()).ok(), "task snapshot persisted");

    struct stat st {};
    Check(stat(path.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600, "mode 0600 enforced");

    auto loaded = store.Load();
    Check(loaded.ok() && loaded.value().size() == 1 &&
              loaded.value()[0].state == TaskState::kRunning &&
              loaded.value()[0].progress_percent == 42,
          "running task reloaded accurately");

    unlink(path.c_str());
    rmdir(dir.c_str());
    std::cout << "All posix task store tests passed\n";
    return 0;
}
