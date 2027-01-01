#include "adamz/customization/theme_presets.h"

#include <cstdlib>
#include <iostream>
#include <set>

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
    auto presets = BuiltinThemePresets();
    Check(presets.size() == 5, "five built-in presets provided");

    std::set<std::string> ids;
    for (const auto& preset : presets) {
        Check(ids.insert(preset.id).second, "preset IDs unique");
        Check(preset.id == preset.profile.id, "preset ID matches profile ID");
        auto validation = ValidateTheme(preset.profile);
        if (!validation.valid) {
            std::cerr << "Invalid preset " << preset.id << ": "
                      << (validation.errors.empty() ? "unknown" : validation.errors.front())
                      << '\n';
            return 1;
        }
        auto typo = BuildTypographyTokens(preset.profile);
        Check(typo.caption_sp < typo.body_sp && typo.body_sp < typo.subtitle_sp &&
                  typo.title_sp < typo.headline_sp,
              "typography hierarchy monotonic");
    }

    auto hc_dark = FindThemePreset("adamz.high_contrast_dark");
    Check(hc_dark.has_value() && hc_dark->profile.metrics.high_contrast &&
              hc_dark->profile.metrics.reduce_motion &&
              hc_dark->profile.metrics.motion_scale == 0.0F,
          "high contrast dark enforces reduced motion");

    Check(!FindThemePreset("adamz.nonexistent").has_value(), "missing preset returns nullopt");

    auto icons = BuiltinRecoveryIcons();
    Check(icons.size() >= 12, "recovery icons populated");
    std::set<std::string> icon_ids;
    for (const auto& icon : icons) {
        Check(icon_ids.insert(icon.id).second, "icon IDs unique");
        Check(!icon.resource_name.empty() && !icon.fallback_glyph.empty(),
              "icon has resource name and fallback glyph");
    }
    Check(FindRecoveryIcon("history").has_value(), "history icon found");
    Check(!FindRecoveryIcon("missing").has_value(), "missing icon returns nullopt");

    std::cout << "All theme presets tests passed\n";
    return 0;
}
