#include "adamz/customization/theme_presets.h"

#include <algorithm>

namespace adamz::customization {
namespace {

ThemeProfile AmoledElectricTheme() {
    ThemeProfile p;
    p.id = "adamz.amoled_electric";
    p.display_name = "Adamz Electric AMOLED";
    p.colors.background = 0xFF000000;
    p.colors.surface = 0xFF0A0F1A;
    p.colors.elevated_surface = 0xFF141C2E;
    p.colors.text_primary = 0xFFF7F9FF;
    p.colors.text_secondary = 0xFFB9C6E0;
    p.colors.accent = 0xFF4D88FF;
    p.colors.border = 0xFF2B3A57;
    p.colors.success = 0xFF4AD29F;
    p.colors.warning = 0xFFFFC966;
    p.colors.danger = 0xFFFF6B7D;
    p.metrics.corner_radius = 20.0F;
    return p;
}

ThemeProfile HighContrastDarkTheme() {
    ThemeProfile p;
    p.id = "adamz.high_contrast_dark";
    p.display_name = "High Contrast Dark";
    p.colors.background = 0xFF000000;
    p.colors.surface = 0xFF0D0D0D;
    p.colors.elevated_surface = 0xFF1A1A1A;
    p.colors.text_primary = 0xFFFFFFFF;
    p.colors.text_secondary = 0xFFE5E5E5;
    p.colors.accent = 0xFF6EA8FF;
    p.colors.border = 0xFFFFFFFF;
    p.colors.success = 0xFF66FF99;
    p.colors.warning = 0xFFFFE066;
    p.colors.danger = 0xFFFF8080;
    p.metrics.high_contrast = true;
    p.metrics.reduce_motion = true;
    p.metrics.motion_scale = 0.0F;
    p.metrics.body_text_size = 16.0F;
    p.metrics.title_text_size = 24.0F;
    return p;
}

ThemeProfile HighContrastLightTheme() {
    ThemeProfile p;
    p.id = "adamz.high_contrast_light";
    p.display_name = "High Contrast Light";
    p.colors.background = 0xFFFFFFFF;
    p.colors.surface = 0xFFF5F5F5;
    p.colors.elevated_surface = 0xFFEBEBEB;
    p.colors.text_primary = 0xFF000000;
    p.colors.text_secondary = 0xFF1A1A1A;
    p.colors.accent = 0xFF0038A8;
    p.colors.border = 0xFF000000;
    p.colors.success = 0xFF005C36;
    p.colors.warning = 0xFF6B4100;
    p.colors.danger = 0xFF8C001A;
    p.metrics.high_contrast = true;
    p.metrics.reduce_motion = true;
    p.metrics.motion_scale = 0.0F;
    p.metrics.body_text_size = 16.0F;
    p.metrics.title_text_size = 24.0F;
    return p;
}

}  // namespace

TypographyTokens BuildTypographyTokens(const ThemeProfile& profile) {
    TypographyTokens t;
    t.body_sp = std::clamp(profile.metrics.body_text_size, 12.0F, 24.0F);
    t.caption_sp = std::max(10.0F, t.body_sp - 2.0F);
    t.subtitle_sp = t.body_sp + 3.0F;
    t.title_sp = std::clamp(profile.metrics.title_text_size, 18.0F, 36.0F);
    t.headline_sp = t.title_sp + 6.0F;
    t.line_height_multiplier = profile.metrics.high_contrast ? 1.45F : 1.35F;
    return t;
}

std::vector<IconToken> BuiltinRecoveryIcons() {
    return {
        {"home", "ic_adamz_home", "[H]"},
        {"install", "ic_adamz_install", "[I]"},
        {"backup", "ic_adamz_backup", "[B]"},
        {"restore", "ic_adamz_restore", "[R]"},
        {"wipe", "ic_adamz_wipe", "[W]"},
        {"mount", "ic_adamz_mount", "[M]"},
        {"files", "ic_adamz_files", "[F]"},
        {"reboot", "ic_adamz_reboot", "[P]"},
        {"diagnostics", "ic_adamz_diagnostics", "[D]"},
        {"hardware", "ic_adamz_hardware", "[C]"},
        {"history", "ic_adamz_history", "[L]"},
        {"settings", "ic_adamz_settings", "[S]"},
    };
}

std::optional<IconToken> FindRecoveryIcon(const std::string& id) {
    const auto icons = BuiltinRecoveryIcons();
    const auto it = std::find_if(icons.begin(), icons.end(),
                                 [&id](const IconToken& icon) { return icon.id == id; });
    if (it == icons.end()) return std::nullopt;
    return *it;
}

std::vector<ThemePreset> BuiltinThemePresets() {
    return {
        {"adamz.midnight", "dark", DefaultDarkTheme()},
        {"adamz.daylight", "light", DefaultLightTheme()},
        {"adamz.amoled_electric", "dark", AmoledElectricTheme()},
        {"adamz.high_contrast_dark", "accessibility", HighContrastDarkTheme()},
        {"adamz.high_contrast_light", "accessibility", HighContrastLightTheme()},
    };
}

std::optional<ThemePreset> FindThemePreset(const std::string& id) {
    const auto presets = BuiltinThemePresets();
    const auto it = std::find_if(presets.begin(), presets.end(),
                                 [&id](const ThemePreset& preset) { return preset.id == id; });
    if (it == presets.end()) return std::nullopt;
    return *it;
}

}  // namespace adamz::customization
