#include "adamz/customization/settings_profiles.h"

#include <cstdlib>
#include <iostream>

using namespace adamz::customization;

namespace {

void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}

}  // namespace

int main() {
    SettingsProfileCatalog catalog;
    Check(catalog.ActiveProfileName() == "default", "starts on default profile");
    Check(!catalog.DeleteProfile("default").ok(), "default profile protected");

    auto night = DefaultRecoverySettings();
    night.profile_name = "night";
    night.brightness_percent = 20;
    Check(catalog.SaveProfile(night).ok(), "night profile saved");
    Check(catalog.SwitchActive("night").ok() &&
              catalog.ActiveSettings().brightness_percent == 20,
          "switched to night profile");

    Check(catalog.ListProfileNames().size() == 2, "two profiles listed");
    Check(catalog.DeleteProfile("night").ok() &&
              catalog.ActiveProfileName() == "default",
          "deleting active profile falls back to default");

    Check(!catalog.SwitchActive("missing").ok(), "switching to missing profile fails");
    std::cout << "All settings profiles tests passed\n";
    return 0;
}
