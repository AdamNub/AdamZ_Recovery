#pragma once

#include <cstddef>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::ui {

constexpr std::size_t kMaxLocales = 32;
constexpr std::size_t kMaxStringsPerLocale = 512;
constexpr std::size_t kMaxLocaleKeyLength = 64;
constexpr std::size_t kMaxLocaleValueLength = 256;
constexpr std::size_t kMaxFormatArgs = 8;

// Validates a restricted BCP-47 locale tag (e.g. "en", "en-US", "hi", "zh-Hans").
bool IsValidLocaleTag(const std::string& locale_tag);

// Thread-safe translation catalog with deterministic fallback resolution:
// exact locale (e.g. "en-US") -> base language ("en") -> default fallback ("en").
// Keys are validated dot/underscore identifiers. Default built-in English strings
// are ASCII-safe for bitmap recovery fonts; registered locales may use UTF-8.
class LocalizationCatalog final {
public:
    LocalizationCatalog();

    // Registers or replaces a locale string table after validating all keys and values.
    core::Result<bool> RegisterLocale(
        const std::string& locale_tag,
        const std::unordered_map<std::string, std::string>& strings);

    // Sets the active locale. Rejects invalid or unregistered tags (base language
    // match is allowed only when registered).
    core::Result<bool> SetActiveLocale(const std::string& locale_tag);

    std::string ActiveLocale() const;
    std::vector<std::string> RegisteredLocales() const;

    // Resolves a key through active locale -> base language -> fallback locale.
    // Returns the key itself if no translation exists.
    std::string Translate(const std::string& key) const;

    // Resolves a key and substitutes {0}, {1}, ... placeholders cleanly in a single pass.
    // Missing placeholder arguments leave the token untouched; oversized output is truncated.
    std::string Format(const std::string& key,
                       const std::vector<std::string>& args) const;

    // Loads built-in ASCII-safe English recovery UI strings under "en".
    void LoadBuiltinEnglish();

private:
    std::string LookupUnlocked(const std::string& key) const;
    static std::string BaseLanguage(const std::string& locale_tag);

    mutable std::mutex mutex_;
    std::string active_locale_{"en"};
    std::string fallback_locale_{"en"};
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> tables_;
};

}  // namespace adamz::ui
