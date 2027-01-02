#include "adamz/ui/localization.h"

#include <algorithm>
#include <cctype>

namespace adamz::ui {
namespace {

constexpr std::size_t kMaxFormattedOutputLength = 512;

core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "localization", false, false};
}

bool IsSafeKey(const std::string& key) {
    if (key.empty() || key.size() > kMaxLocaleKeyLength) return false;
    return std::all_of(key.begin(), key.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
               c == '.' || c == '_' || c == '-';
    });
}

bool IsValidUtf8(const std::string& value) {
    std::size_t i = 0;
    while (i < value.size()) {
        const unsigned char lead = static_cast<unsigned char>(value[i]);
        if (lead <= 0x7f) { ++i; continue; }
        std::size_t continuation = 0;
        if (lead >= 0xc2 && lead <= 0xdf) continuation = 1;
        else if (lead >= 0xe0 && lead <= 0xef) continuation = 2;
        else if (lead >= 0xf0 && lead <= 0xf4) continuation = 3;
        else return false;
        if (i + continuation >= value.size()) return false;
        for (std::size_t j = 1; j <= continuation; ++j) {
            const unsigned char next = static_cast<unsigned char>(value[i + j]);
            if (next < 0x80 || next > 0xbf) return false;
            if (j == 1 && ((lead == 0xe0 && next < 0xa0) ||
                           (lead == 0xed && next > 0x9f) ||
                           (lead == 0xf0 && next < 0x90) ||
                           (lead == 0xf4 && next > 0x8f))) return false;
        }
        i += continuation + 1;
    }
    return true;
}

bool IsSafeValue(const std::string& value) {
    if (value.empty() || value.size() > kMaxLocaleValueLength || !IsValidUtf8(value))
        return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return c >= 0x20 && c != 0x7f;
    });
}

std::string NormalizeTag(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    bool after_dash = false;
    std::size_t segment_len = 0;
    for (unsigned char c : raw) {
        if (c == '-') {
            out.push_back('-');
            after_dash = true;
            segment_len = 0;
            continue;
        }
        if (!after_dash) {
            out.push_back(static_cast<char>(std::tolower(c)));
        } else {
            ++segment_len;
            // Region subtags (2 chars) stay uppercase; script subtags (4 chars) title-case.
            out.push_back(static_cast<char>(
                segment_len == 1 ? std::toupper(c) : std::tolower(c)));
        }
    }
    // Uppercase 2-letter region subtags (e.g. "en-Us" -> "en-US").
    const auto dash = out.find('-');
    if (dash != std::string::npos && out.size() - dash - 1 == 2) {
        out[dash + 1] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[dash + 1])));
        out[dash + 2] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[dash + 2])));
    }
    return out;
}

}  // namespace

bool IsValidLocaleTag(const std::string& locale_tag) {
    if (locale_tag.size() < 2 || locale_tag.size() > 12) return false;
    std::size_t dash_count = 0;
    std::size_t seg_len = 0;
    std::size_t first_len = 0;
    for (unsigned char c : locale_tag) {
        if (c == '-') {
            if (dash_count > 0 || seg_len < 2 || seg_len > 3) return false;
            first_len = seg_len;
            seg_len = 0;
            ++dash_count;
            continue;
        }
        if (!std::isalpha(c)) return false;
        ++seg_len;
    }
    if (dash_count == 0) return seg_len >= 2 && seg_len <= 3;
    return first_len >= 2 && first_len <= 3 && (seg_len == 2 || seg_len == 4);
}

LocalizationCatalog::LocalizationCatalog() {
    LoadBuiltinEnglish();
}

void LocalizationCatalog::LoadBuiltinEnglish() {
    std::lock_guard<std::mutex> lock(mutex_);
    tables_["en"] = {
        {"app.title", "Adamz Recovery"},
        {"nav.home", "Home"},
        {"nav.install", "Install"},
        {"nav.backup", "Backup"},
        {"nav.restore", "Restore"},
        {"nav.wipe", "Wipe"},
        {"nav.mount", "Mount"},
        {"nav.files", "Files"},
        {"nav.reboot", "Reboot"},
        {"nav.settings", "Appearance"},
        {"nav.diagnostics", "Diagnostics"},
        {"nav.hardware", "Hardware Info"},
        {"nav.history", "Install History"},
        {"action.confirm", "Confirm"},
        {"action.cancel", "Cancel"},
        {"action.back", "Back"},
        {"action.export", "Export"},
        {"action.refresh", "Refresh"},
        {"action.clear", "Clear"},
        {"status.ready", "Ready"},
        {"status.running", "Running"},
        {"status.succeeded", "Completed"},
        {"status.failed", "Failed"},
        {"status.cancelled", "Cancelled"},
        {"status.partial", "Partial completion"},
        {"status.recovery_required", "Recovery required"},
        {"status.unknown", "Unknown"},
        {"status.read_only", "Read-only"},
        {"status.unverified", "Unverified"},
        {"reboot.system", "Reboot to System"},
        {"reboot.recovery", "Reboot to Recovery"},
        {"reboot.bootloader", "Reboot to Bootloader"},
        {"reboot.fastboot", "Reboot to Fastboot"},
        {"reboot.power_off", "Power Off"},
        {"safety.confirm_critical", "Confirm critical action: {0}"},
        {"safety.operation_blocked", "Action blocked while {0} is running"},
        {"storage.capacity", "{0} free of {1}"},
        {"history.entry_summary", "{0} ({1})"},
        {"diagnostics.export_prompt", "Export {0} diagnostic events?"},
    };
}

core::Result<bool> LocalizationCatalog::RegisterLocale(
    const std::string& locale_tag,
    const std::unordered_map<std::string, std::string>& strings) {
    if (!IsValidLocaleTag(locale_tag)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Invalid locale tag"));
    }
    if (strings.empty() || strings.size() > kMaxStringsPerLocale) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Locale string table size out of bounds"));
    }
    for (const auto& [key, value] : strings) {
        if (!IsSafeKey(key) || !IsSafeValue(value)) {
            return core::Result<bool>::Failure(
                MakeError(core::ErrorCode::kInvalidArgument,
                          "Locale table contains invalid key or value"));
        }
    }

    const std::string normalized = NormalizeTag(locale_tag);
    std::lock_guard<std::mutex> lock(mutex_);
    if (tables_.find(normalized) == tables_.end() && tables_.size() >= kMaxLocales) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kResourceBusy, "Maximum locale count reached"));
    }
    tables_[normalized] = strings;
    return core::Result<bool>::Success(true);
}

core::Result<bool> LocalizationCatalog::SetActiveLocale(const std::string& locale_tag) {
    if (!IsValidLocaleTag(locale_tag)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Invalid locale tag"));
    }
    const std::string normalized = NormalizeTag(locale_tag);
    const std::string base = BaseLanguage(normalized);

    std::lock_guard<std::mutex> lock(mutex_);
    if (tables_.find(normalized) == tables_.end() && tables_.find(base) == tables_.end()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kTargetNotFound, "Locale is not registered"));
    }
    active_locale_ = normalized;
    return core::Result<bool>::Success(true);
}

std::string LocalizationCatalog::ActiveLocale() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return active_locale_;
}

std::vector<std::string> LocalizationCatalog::RegisteredLocales() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> locales;
    locales.reserve(tables_.size());
    for (const auto& [tag, _] : tables_) {
        locales.push_back(tag);
    }
    std::sort(locales.begin(), locales.end());
    return locales;
}

std::string LocalizationCatalog::BaseLanguage(const std::string& locale_tag) {
    const auto dash = locale_tag.find('-');
    if (dash == std::string::npos) return locale_tag;
    return locale_tag.substr(0, dash);
}

std::string LocalizationCatalog::LookupUnlocked(const std::string& key) const {
    const auto exact = tables_.find(active_locale_);
    if (exact != tables_.end()) {
        const auto it = exact->second.find(key);
        if (it != exact->second.end()) return it->second;
    }

    const std::string base = BaseLanguage(active_locale_);
    if (base != active_locale_) {
        const auto base_table = tables_.find(base);
        if (base_table != tables_.end()) {
            const auto it = base_table->second.find(key);
            if (it != base_table->second.end()) return it->second;
        }
    }

    const auto fallback = tables_.find(fallback_locale_);
    if (fallback != tables_.end()) {
        const auto it = fallback->second.find(key);
        if (it != fallback->second.end()) return it->second;
    }
    return key;
}

std::string LocalizationCatalog::Translate(const std::string& key) const {
    if (!IsSafeKey(key)) return key;
    std::lock_guard<std::mutex> lock(mutex_);
    return LookupUnlocked(key);
}

std::string LocalizationCatalog::Format(const std::string& key,
                                        const std::vector<std::string>& args) const {
    std::string pattern;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pattern = IsSafeKey(key) ? LookupUnlocked(key) : key;
    }

    std::string out;
    out.reserve(std::min<std::size_t>(pattern.size() + 32, kMaxFormattedOutputLength));
    const std::size_t bounded_args = std::min(args.size(), kMaxFormatArgs);

    for (std::size_t i = 0; i < pattern.size() && out.size() < kMaxFormattedOutputLength; ++i) {
        if (pattern[i] == '{' && i + 2 < pattern.size() &&
            pattern[i + 1] >= '0' && pattern[i + 1] <= '7' && pattern[i + 2] == '}') {
            const std::size_t index = static_cast<std::size_t>(pattern[i + 1] - '0');
            if (index < bounded_args) {
                const std::size_t remaining = kMaxFormattedOutputLength - out.size();
                out.append(args[index], 0, std::min(remaining, args[index].size()));
                i += 2;
                continue;
            }
        }
        out.push_back(pattern[i]);
    }
    return out;
}

}  // namespace adamz::ui
