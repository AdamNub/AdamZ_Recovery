#include "adamz/customization/theme_codec.h"

#include <cctype>
#include <cstdio>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <sstream>

namespace adamz::customization {
namespace {

core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "theme-codec", false, false};
}

std::string EscapeJson(const std::string& input) {
    std::string out;
    out.reserve(input.size() + 4);
    for (unsigned char c : input) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            default: out.push_back(static_cast<char>(c)); break;
        }
    }
    return out;
}

std::string FormatColorHex(std::uint32_t argb) {
    char buf[12];
    std::snprintf(buf, sizeof(buf), "#%08X", argb);
    return buf;
}

bool ParseColorHex(const std::string& s, std::uint32_t& out) {
    if (s.size() != 9 || s[0] != '#') return false;
    std::uint32_t value = 0;
    for (std::size_t i = 1; i < 9; ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        std::uint32_t digit = 0;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'A' && c <= 'F') digit = 10 + (c - 'A');
        else if (c >= 'a' && c <= 'f') digit = 10 + (c - 'a');
        else return false;
        value = (value << 4U) | digit;
    }
    out = value;
    return true;
}

bool ParseFloatStrict(const std::string& s, float& out) {
    if (s.empty()) return false;
    std::istringstream in(s);
    in.imbue(std::locale::classic());
    float value = 0.0F;
    if (!(in >> value)) return false;
    in >> std::ws;
    if (!in.eof()) return false;
    out = value;
    return true;
}

class JsonCursor {
public:
    explicit JsonCursor(const std::string& input) : s_(input) {}

    void SkipWs() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) {
            ++pos_;
        }
    }

    bool Consume(char expected) {
        SkipWs();
        if (pos_ >= s_.size() || s_[pos_] != expected) return false;
        ++pos_;
        return true;
    }

    bool ParseString(std::string& out) {
        SkipWs();
        if (pos_ >= s_.size() || s_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            const unsigned char c = static_cast<unsigned char>(s_[pos_++]);
            if (c == '"') return true;
            if (c < 0x20) return false;
            if (c == '\\') {
                if (pos_ >= s_.size()) return false;
                const char esc = s_[pos_++];
                if (esc == '"' || esc == '\\') out.push_back(esc);
                else return false;
            } else {
                out.push_back(static_cast<char>(c));
            }
            if (out.size() > 128) return false;
        }
        return false;
    }

    bool ParseToken(std::string& out) {
        SkipWs();
        out.clear();
        while (pos_ < s_.size()) {
            const char c = s_[pos_];
            if (c == ',' || c == '}' || std::isspace(static_cast<unsigned char>(c))) break;
            out.push_back(c);
            ++pos_;
            if (out.size() > 32) return false;
        }
        return !out.empty();
    }

    bool AtEnd() {
        SkipWs();
        return pos_ == s_.size();
    }

private:
    const std::string& s_;
    std::size_t pos_{0};
};

bool ParseFlatObject(const std::string& json,
                     std::map<std::string, std::string>& strings,
                     std::map<std::string, std::string>& primitives) {
    JsonCursor cur(json);
    if (!cur.Consume('{')) return false;
    bool first = true;
    while (true) {
        cur.SkipWs();
        if (cur.Consume('}')) return cur.AtEnd();
        if (!first && !cur.Consume(',')) return false;
        first = false;

        std::string key;
        if (!cur.ParseString(key) || !cur.Consume(':')) return false;
        if (strings.count(key) || primitives.count(key)) return false;  // No duplicate keys.

        cur.SkipWs();
        std::string value;
        if (cur.ParseString(value)) {
            strings[key] = std::move(value);
        } else if (cur.ParseToken(value)) {
            primitives[key] = std::move(value);
        } else {
            return false;
        }
        if (strings.size() + primitives.size() > 32) return false;
    }
}

bool ParseBool(const std::string& token, bool& out) {
    if (token == "true") { out = true; return true; }
    if (token == "false") { out = false; return true; }
    return false;
}

}  // namespace

core::Result<std::string> ExportThemeJson(const ThemeProfile& profile) {
    auto validation = ValidateTheme(profile);
    if (!validation.valid) {
        return core::Result<std::string>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument,
                      validation.errors.empty() ? "Invalid theme profile"
                                                : validation.errors.front()));
    }
    for (unsigned char c : profile.display_name) {
        if (c < 0x20 || c == 0x7f) {
            return core::Result<std::string>::Failure(
                MakeError(core::ErrorCode::kInvalidArgument,
                          "Display name contains control characters"));
        }
    }

    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(6)
        << "{"
        << "\"version\":1,"
        << "\"id\":\"" << EscapeJson(profile.id) << "\","
        << "\"display_name\":\"" << EscapeJson(profile.display_name) << "\","
        << "\"background\":\"" << FormatColorHex(profile.colors.background) << "\","
        << "\"surface\":\"" << FormatColorHex(profile.colors.surface) << "\","
        << "\"elevated_surface\":\"" << FormatColorHex(profile.colors.elevated_surface) << "\","
        << "\"text_primary\":\"" << FormatColorHex(profile.colors.text_primary) << "\","
        << "\"text_secondary\":\"" << FormatColorHex(profile.colors.text_secondary) << "\","
        << "\"accent\":\"" << FormatColorHex(profile.colors.accent) << "\","
        << "\"border\":\"" << FormatColorHex(profile.colors.border) << "\","
        << "\"success\":\"" << FormatColorHex(profile.colors.success) << "\","
        << "\"warning\":\"" << FormatColorHex(profile.colors.warning) << "\","
        << "\"danger\":\"" << FormatColorHex(profile.colors.danger) << "\","
        << "\"base_spacing\":" << profile.metrics.base_spacing << ","
        << "\"corner_radius\":" << profile.metrics.corner_radius << ","
        << "\"control_height\":" << profile.metrics.control_height << ","
        << "\"body_text_size\":" << profile.metrics.body_text_size << ","
        << "\"title_text_size\":" << profile.metrics.title_text_size << ","
        << "\"motion_scale\":" << profile.metrics.motion_scale << ","
        << "\"reduce_motion\":" << (profile.metrics.reduce_motion ? "true" : "false") << ","
        << "\"high_contrast\":" << (profile.metrics.high_contrast ? "true" : "false") << ","
        << "\"density\":" << static_cast<int>(profile.metrics.density)
        << "}";

    std::string doc = out.str();
    if (doc.size() > kMaxThemeDocumentBytes) {
        return core::Result<std::string>::Failure(
            MakeError(core::ErrorCode::kStorageFull, "Exported theme exceeds size bound"));
    }
    return core::Result<std::string>::Success(std::move(doc));
}

core::Result<ThemeProfile> ImportThemeJson(const std::string& json) {
    if (json.empty() || json.size() > kMaxThemeDocumentBytes) {
        return core::Result<ThemeProfile>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Theme document size out of bounds"));
    }
    std::map<std::string, std::string> strings;
    std::map<std::string, std::string> primitives;
    if (!ParseFlatObject(json, strings, primitives)) {
        return core::Result<ThemeProfile>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Malformed theme JSON document"));
    }
    if (primitives.count("version") != 1 || primitives["version"] != "1") {
        return core::Result<ThemeProfile>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Unsupported theme document version"));
    }

    auto require_str = [&](const char* key, std::string& out) -> bool {
        const auto it = strings.find(key);
        if (it == strings.end()) return false;
        out = it->second;
        return true;
    };
    auto require_color = [&](const char* key, std::uint32_t& out) -> bool {
        std::string hex;
        return require_str(key, hex) && ParseColorHex(hex, out);
    };
    auto require_float = [&](const char* key, float& out) -> bool {
        const auto it = primitives.find(key);
        return it != primitives.end() && ParseFloatStrict(it->second, out);
    };
    auto require_bool = [&](const char* key, bool& out) -> bool {
        const auto it = primitives.find(key);
        return it != primitives.end() && ParseBool(it->second, out);
    };

    ThemeProfile p;
    int density = -1;
    bool density_ok = false;
    if (const auto it = primitives.find("density"); it != primitives.end()) {
        if (it->second == "0") { density = 0; density_ok = true; }
        else if (it->second == "1") { density = 1; density_ok = true; }
        else if (it->second == "2") { density = 2; density_ok = true; }
    }

    if (strings.size() != 12 || primitives.size() != 10 ||
        !require_str("id", p.id) ||
        !require_str("display_name", p.display_name) ||
        !require_color("background", p.colors.background) ||
        !require_color("surface", p.colors.surface) ||
        !require_color("elevated_surface", p.colors.elevated_surface) ||
        !require_color("text_primary", p.colors.text_primary) ||
        !require_color("text_secondary", p.colors.text_secondary) ||
        !require_color("accent", p.colors.accent) ||
        !require_color("border", p.colors.border) ||
        !require_color("success", p.colors.success) ||
        !require_color("warning", p.colors.warning) ||
        !require_color("danger", p.colors.danger) ||
        !require_float("base_spacing", p.metrics.base_spacing) ||
        !require_float("corner_radius", p.metrics.corner_radius) ||
        !require_float("control_height", p.metrics.control_height) ||
        !require_float("body_text_size", p.metrics.body_text_size) ||
        !require_float("title_text_size", p.metrics.title_text_size) ||
        !require_float("motion_scale", p.metrics.motion_scale) ||
        !require_bool("reduce_motion", p.metrics.reduce_motion) ||
        !require_bool("high_contrast", p.metrics.high_contrast) ||
        !density_ok) {
        return core::Result<ThemeProfile>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument,
                      "Theme JSON missing, extra, or invalid field"));
    }

    p.metrics.density = static_cast<Density>(density);
    auto validation = ValidateTheme(p);
    if (!validation.valid) {
        return core::Result<ThemeProfile>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument,
                      validation.errors.empty() ? "Imported theme failed validation"
                                                : validation.errors.front()));
    }
    return core::Result<ThemeProfile>::Success(std::move(p));
}

}  // namespace adamz::customization
