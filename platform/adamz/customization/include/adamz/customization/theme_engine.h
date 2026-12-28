#pragma once
#include <cstdint>
#include <string>
#include <vector>
namespace adamz::customization {
enum class Density { kCompact, kBalanced, kComfortable };
struct ThemeColors {
 std::uint32_t background{0xFF0C0F18}, surface{0xFF191E2B}, elevated_surface{0xFF222A3B};
 std::uint32_t text_primary{0xFFF4F6FC}, text_secondary{0xFFB8C2D8}, accent{0xFF5C7DFF};
 std::uint32_t border{0xFF3A455C}, success{0xFF45C99A}, warning{0xFFFFC45C}, danger{0xFFFF667A};
};
struct ThemeMetrics {
 float base_spacing{8.0F}, corner_radius{18.0F}, control_height{48.0F};
 float body_text_size{14.0F}, title_text_size{22.0F}, motion_scale{1.0F};
 bool reduce_motion{false}, high_contrast{false};
 Density density{Density::kBalanced};
};
struct ThemeProfile {
 std::string id{"adamz.midnight"}, display_name{"Adamz Midnight"};
 ThemeColors colors{}; ThemeMetrics metrics{};
};
struct ThemeValidation { bool valid{false}; std::vector<std::string> errors; };
double ContrastRatio(std::uint32_t foreground, std::uint32_t background);
ThemeProfile DefaultDarkTheme();
ThemeProfile DefaultLightTheme();
ThemeValidation ValidateTheme(const ThemeProfile& profile);
class IThemeProfileStore {
public:
 virtual ~IThemeProfileStore() = default;
 // Implementations must replace a profile atomically; never expose partial settings.
 virtual bool Load(ThemeProfile& profile) = 0;
 virtual bool Save(const ThemeProfile& profile) = 0;
};

class ThemeEngine {
public:
 ThemeEngine();
 explicit ThemeEngine(ThemeProfile initial);
 ThemeValidation Apply(const ThemeProfile& profile);
 ThemeValidation ApplyAndPersist(const ThemeProfile& profile, IThemeProfileStore& store);
 ThemeValidation Restore(IThemeProfileStore& store);
 const ThemeProfile& Current() const noexcept;
 void Reset();
private:
 ThemeProfile current_;
};
}  // namespace adamz::customization
