#include "adamz/customization/settings_manager.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace adamz::customization;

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
    std::string tmpl = base + "/adamz-settings-XXXXXX";
    std::vector<char> buf(tmpl.begin(), tmpl.end());
    buf.push_back('\0');
    char* created = mkdtemp(buf.data());
    Check(created != nullptr, "mkdtemp succeeded");
    return std::string(created);
}

}  // namespace

int main() {
    const std::string dir = MakeTempDir();
    const std::string path = dir + "/settings.db";
    const std::string link = dir + "/settings_link.db";

    PosixSettingsStore store(path);
    SettingsManager manager(&store);
    Check(manager.LoadOrDefault().ok() && manager.Current().brightness_percent == 75,
          "missing file loads defaults");

    auto bad_bright = DefaultRecoverySettings();
    bad_bright.brightness_percent = 5;
    Check(!manager.Update(bad_bright).ok(), "too-low brightness rejected");

    auto no_confirm = DefaultRecoverySettings();
    no_confirm.confirm_critical_actions = false;
    Check(!manager.Update(no_confirm).ok(), "disabling critical confirm denied");

    auto updated = DefaultRecoverySettings();
    updated.profile_name = "night";
    updated.brightness_percent = 30;
    updated.screen_timeout_sec = 60;
    updated.timezone_offset_minutes = 330;
    updated.locale_tag = "hi-Latn";
    updated.theme_id = "adamz.amoled_electric";
    Check(manager.Update(updated).ok(), "valid settings saved");

    struct stat st {};
    Check(stat(path.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600,
          "settings file written with mode 0600");

    SettingsManager reloaded(&store);
    Check(reloaded.LoadOrDefault().ok() && reloaded.Current().profile_name == "night" &&
              reloaded.Current().brightness_percent == 30 &&
              reloaded.Current().timezone_offset_minutes == 330 &&
              reloaded.Current().locale_tag == "hi-Latn",
          "settings reloaded accurately");

    Check(symlink(path.c_str(), link.c_str()) == 0, "symlink created");
    Check(!PosixSettingsStore(link).Load().ok(), "symlink rejected");
    unlink(link.c_str());

    Check(chmod(path.c_str(), 0644) == 0, "chmod 0644");
    Check(!store.Load().ok(), "permissive mode rejected");
    Check(chmod(path.c_str(), 0600) == 0, "restore 0600");

    {
        std::ofstream tamper(path, std::ios::binary | std::ios::app);
        tamper << "CORRUPT";
    }
    Check(!reloaded.LoadOrDefault().ok() && reloaded.Current().brightness_percent == 75,
          "corrupted file fails closed to defaults");

    unlink(path.c_str());
    rmdir(dir.c_str());
    std::cout << "All settings manager tests passed\n";
    return 0;
}
