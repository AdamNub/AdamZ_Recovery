#pragma once

#include <cstdint>
#include <mutex>
#include <string>

#include "adamz/core/types.h"

namespace adamz::customization {

struct RecoverySettings {
    std::string profile_name{"default"};
    int brightness_percent{75};             // 10..100
    std::uint32_t screen_timeout_sec{120};  // 15..3600 (0 = never)
    bool vibration_enabled{true};
    int haptics_strength{2};                // 0..3
    int timezone_offset_minutes{0};         // -720..840
    bool use_24h_clock{true};
    std::string locale_tag{"en"};
    std::string theme_id{"adamz.midnight"};
    bool confirm_critical_actions{true};    // Must stay true in safe profiles.
    bool default_mount_read_only{true};
};

class ISettingsStore {
public:
    virtual ~ISettingsStore() = default;
    virtual core::Result<RecoverySettings> Load() = 0;
    virtual core::Result<bool> Save(const RecoverySettings& settings) = 0;
};

RecoverySettings DefaultRecoverySettings();
core::Result<bool> ValidateRecoverySettings(const RecoverySettings& settings);

// Thread-safe recovery settings manager with validation, safe defaults,
// and atomic persistence through an injected ISettingsStore.
class SettingsManager final {
public:
    explicit SettingsManager(ISettingsStore* store = nullptr);

    core::Result<bool> LoadOrDefault();
    RecoverySettings Current() const;
    core::Result<bool> Update(const RecoverySettings& settings);
    core::Result<bool> ResetToDefaults();

private:
    ISettingsStore* store_;
    mutable std::mutex mutex_;
    RecoverySettings current_;
};

// Crash-safe, owner-only POSIX settings store (mode 0600, O_NOFOLLOW,
// single-link regular-file check, FNV-1a checksum, fsync + atomic rename).
class PosixSettingsStore final : public ISettingsStore {
public:
    explicit PosixSettingsStore(std::string path);

    core::Result<RecoverySettings> Load() override;
    core::Result<bool> Save(const RecoverySettings& settings) override;
    const std::string& Path() const noexcept { return path_; }

private:
    std::string path_;
};

}  // namespace adamz::customization
