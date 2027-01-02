#include "adamz/customization/theme_codec.h"

#include <cstdlib>
#include <iostream>

using namespace adamz::customization;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

}  // namespace

int main() {
    auto light = DefaultLightTheme();
    light.display_name = "Adamz \"Daylight\" \\ Test";
    light.metrics.reduce_motion = true;
    light.metrics.motion_scale = 0.0F;
    light.metrics.density = Density::kComfortable;

    auto exported = ExportThemeJson(light);
    Check(exported.ok(), "valid theme exported to JSON");

    auto imported = ImportThemeJson(exported.value());
    Check(imported.ok(), "exported theme re-imports cleanly");
    Check(imported.value().id == light.id, "id round-tripped");
    Check(imported.value().display_name == light.display_name, "escaped name round-tripped");
    Check(imported.value().colors.background == light.colors.background, "background round-tripped");
    Check(imported.value().colors.accent == light.colors.accent, "accent round-tripped");
    Check(imported.value().metrics.reduce_motion && imported.value().metrics.motion_scale == 0.0F,
          "motion invariant round-tripped");
    Check(imported.value().metrics.density == Density::kComfortable, "density round-tripped");

    // Low-contrast theme fails export and import.
    auto low_contrast = DefaultDarkTheme();
    low_contrast.colors.text_primary = low_contrast.colors.background;
    Check(!ExportThemeJson(low_contrast).ok(), "low-contrast theme rejected on export");

    // Bad version rejected.
    std::string bad_version = exported.value();
    const auto vpos = bad_version.find("\"version\":1");
    Check(vpos != std::string::npos, "version field present");
    bad_version.replace(vpos, 11, "\"version\":2");
    Check(!ImportThemeJson(bad_version).ok(), "unsupported version rejected");

    // Trailing garbage rejected.
    Check(!ImportThemeJson(exported.value() + " trailing").ok(), "trailing garbage rejected");

    // Duplicate keys rejected.
    std::string dup = "{\"version\":1,\"version\":1}";
    Check(!ImportThemeJson(dup).ok(), "duplicate key rejected");

    // Non-opaque alpha rejected on import via ValidateTheme().
    std::string translucent = exported.value();
    const auto apos = translucent.find("#FFF4F6FB");
    Check(apos != std::string::npos, "background hex present");
    translucent.replace(apos, 9, "#80F4F6FB");
    Check(!ImportThemeJson(translucent).ok(), "translucent color rejected on import");

    std::cout << "All theme codec tests passed\n";
    return 0;
}
