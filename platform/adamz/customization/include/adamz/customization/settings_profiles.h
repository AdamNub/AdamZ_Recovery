#pragma once

#include <cstddef>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "adamz/customization/settings_manager.h"

namespace adamz::customization {

constexpr std::size_t kMaxSettingsProfiles = 16;

// Thread-safe named settings profile catalog. Always preserves the "default"
// profile and validates every stored profile via ValidateRecoverySettings().
class SettingsProfileCatalog final {
public:
    SettingsProfileCatalog();

    core::Result<bool> SaveProfile(const RecoverySettings& settings);
    core::Result<RecoverySettings> LoadProfile(const std::string& profile_name) const;
    core::Result<bool> SwitchActive(const std::string& profile_name);
    core::Result<bool> DeleteProfile(const std::string& profile_name);

    std::string ActiveProfileName() const;
    RecoverySettings ActiveSettings() const;
    std::vector<std::string> ListProfileNames() const;

private:
    mutable std::mutex mutex_;
    std::string active_name_{"default"};
    std::map<std::string, RecoverySettings> profiles_;
};

}  // namespace adamz::customization
