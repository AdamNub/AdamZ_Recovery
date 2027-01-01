#include "adamz/ui/notification_center.h"

#include <cstdlib>
#include <iostream>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace adamz::ui;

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
    std::string tmpl = base + "/adamz-notif-XXXXXX";
    std::vector<char> buf(tmpl.begin(), tmpl.end());
    buf.push_back('\0');
    char* created = mkdtemp(buf.data());
    Check(created != nullptr, "mkdtemp succeeded");
    return std::string(created);
}

}  // namespace

int main() {
    const std::string dir = MakeTempDir();
    const std::string path = dir + "/notifications.db";
    PosixNotificationStore store(path);

    {
        NotificationCenter nc(3, &store);
        Check(nc.Initialize().ok(), "init empty store");
        auto n1 = nc.Post(NotificationSeverity::kInfo, "system", "Booted", "Recovery started", 10);
        auto n2 = nc.Post(NotificationSeverity::kWarning, "storage", "Low space", "Only 10% left", 20);
        auto n3 = nc.Post(NotificationSeverity::kError, "install", "Failed", "Bad signature", 30);
        Check(n1.ok() && n2.ok() && n3.ok(), "posted three notifications");
        Check(nc.UnreadCount() == 3, "three unread");
        Check(nc.MarkRead(n2.value().id).ok() && nc.UnreadCount() == 2, "mark read updates count");
        Check(nc.Dismiss(n1.value().id).ok() && nc.List(false).size() == 2, "dismiss hides item");
        Check(nc.List(false, NotificationSeverity::kError).size() == 1, "severity filter works");
        Check(nc.ClearDismissed().ok() && nc.List(true).size() == 2, "clear dismissed removes item");
    }

    struct stat st {};
    Check(stat(path.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600, "mode 0600 enforced");

    {
        NotificationCenter reloaded(10, &store);
        Check(reloaded.Initialize().ok() && reloaded.List(true).size() == 2, "reloaded two items");
        auto n4 = reloaded.Post(NotificationSeverity::kSuccess, "backup", "Done", "Saved", 40);
        Check(n4.ok() && n4.value().id == 4, "ID sequence continues across reload");
    }

    unlink(path.c_str());
    rmdir(dir.c_str());
    std::cout << "All notification center tests passed\n";
    return 0;
}
