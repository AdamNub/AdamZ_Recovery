#pragma once

#include <optional>
#include <string>
#include <vector>

#include "adamz/customization/theme_engine.h"

namespace adamz::customization {

struct TypographyTokens {
    float caption_sp{12.0F};
    float body_sp{14.0F};
    float subtitle_sp{17.0F};
    float title_sp{22.0F};
    float headline_sp{28.0F};
    float line_height_multiplier{1.35F};
};

struct IconToken {
    std::string id;
    std::string resource_name;
    std::string fallback_glyph;
};

struct ThemePreset {
    std::string id;
    std::string category;  // "dark", "light", or "accessibility"
    ThemeProfile profile;
};

// Reusable typography tokens derived safely from a validated ThemeProfile.
TypographyTokens BuildTypographyTokens(const ThemeProfile& profile);

// Built-in icon token catalog used by the recovery dashboard and dock.
std::vector<IconToken> BuiltinRecoveryIcons();
std::optional<IconToken> FindRecoveryIcon(const std::string& id);

// Built-in validated theme presets (Midnight, Daylight, Electric AMOLED,
// High Contrast Dark, High Contrast Light).
std::vector<ThemePreset> BuiltinThemePresets();
std::optional<ThemePreset> FindThemePreset(const std::string& id);

}  // namespace adamz::customization
