#include "adamz/customization/posix_theme_profile_store.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

using namespace adamz::customization;
namespace {
void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
}
int main() {
    char directory[] = "/tmp/adamz-theme-store-XXXXXX";
    Check(mkdtemp(directory) != nullptr, "temporary directory created");
    const std::string path = std::string(directory) + "/theme.profile";
    PosixThemeProfileStore store(path);
    ThemeProfile daylight = DefaultLightTheme();
    daylight.display_name = "Daylight Profile With Spaces";
    daylight.metrics.density = Density::kComfortable;
    Check(store.Save(daylight), "valid theme saved atomically");

    struct stat st {};
    Check(stat(path.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600,
          "profile file has private permissions");
    Check(chmod(path.c_str(), 0644) == 0, "make profile permissive");
    ThemeProfile rejected;
    Check(!store.Load(rejected), "permissive profile permissions rejected");
    Check(chmod(path.c_str(), 0600) == 0, "restore private profile mode");

    ThemeProfile restored;
    Check(store.Load(restored), "saved theme loads");
    Check(restored.id == daylight.id && restored.display_name == daylight.display_name,
          "string fields round-trip");
    Check(restored.colors.accent == daylight.colors.accent &&
          restored.metrics.density == daylight.metrics.density &&
          restored.metrics.title_text_size == daylight.metrics.title_text_size,
          "theme tokens and metrics round-trip");

    ThemeProfile invalid = daylight;
    invalid.metrics.control_height = 2;
    Check(!store.Save(invalid), "invalid theme cannot be persisted");

    {
        std::ofstream corrupt(path, std::ios::binary | std::ios::trunc);
        corrupt << "not a theme";
    }
    Check(!store.Load(restored), "corrupt profile rejected");
    unlink(path.c_str());
    rmdir(directory);
    std::cout << "All POSIX theme profile store tests passed\n";
}
