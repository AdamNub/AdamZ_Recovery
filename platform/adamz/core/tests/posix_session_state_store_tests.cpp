#include "adamz/core/posix_session_state_store.h"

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
    std::string tmpl = base + "/adamz-session-store-XXXXXX";
    std::vector<char> buf(tmpl.begin(), tmpl.end());
    buf.push_back('\0');
    char* created = mkdtemp(buf.data());
    Check(created != nullptr, "mkdtemp succeeded");
    return std::string(created);
}

}  // namespace

int main() {
    const std::string dir = MakeTempDir();
    const std::string path = dir + "/session.marker";
    PosixSessionStateStore store(path);

    auto first = store.Load();
    Check(first.ok() && !first.value().has_value(), "missing marker returns nullopt");
    Check(!WasPreviousSessionUnclean(first.value()), "no previous marker is clean");

    Check(store.Save({"boot-1", RecoverySessionState::kActive, 100, 0}).ok(), "active saved");
    struct stat st {};
    Check(stat(path.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600, "mode 0600 enforced");

    auto after_crash = store.Load();
    Check(after_crash.ok() && WasPreviousSessionUnclean(after_crash.value()),
          "active marker detected as unclean crash");

    Check(store.Save({"boot-1", RecoverySessionState::kCleanShutdown, 100, 200}).ok(),
          "clean shutdown saved");
    auto after_clean = store.Load();
    Check(after_clean.ok() && !WasPreviousSessionUnclean(after_clean.value()),
          "clean shutdown marker accepted");

    unlink(path.c_str());
    rmdir(dir.c_str());
    std::cout << "All posix session state store tests passed\n";
    return 0;
}
