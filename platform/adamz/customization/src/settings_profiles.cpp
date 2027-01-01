#include "adamz/customization/settings_profiles.h"

namespace adamz::customization {
namespace {

core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "settings-profiles", false, false};
}

}  // namespace

SettingsProfileCatalog::SettingsProfileCatalog() {
    profiles_["default"] = DefaultRecoverySettings();
}

core::Result<bool> SettingsProfileCatalog::SaveProfile(const RecoverySettings& settings) {
    auto valid = ValidateRecoverySettings(settings);
    if (!valid.ok()) return valid;

    std::lock_guard<std::mutex> lock(mutex_);
    if (profiles_.find(settings.profile_name) == profiles_.end() &&
        profiles_.size() >= kMaxSettingsProfiles) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kResourceBusy, "Maximum settings profiles reached"));
    }
    profiles_[settings.profile_name] = settings;
    return core::Result<bool>::Success(true);
}

core::Result<RecoverySettings> SettingsProfileCatalog::LoadProfile(
    const std::string& profile_name) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = profiles_.find(profile_name);
    if (it == profiles_.end()) {
        return core::Result<RecoverySettings>::Failure(
            MakeError(core::ErrorCode::kTargetNotFound, "Settings profile not found"));
    }
    return core::Result<RecoverySettings>::Success(it->second);
}

core::Result<bool> SettingsProfileCatalog::SwitchActive(const std::string& profile_name) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (profiles_.find(profile_name) == profiles_.end()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kTargetNotFound, "Settings profile not found"));
    }
    active_name_ = profile_name;
    return core::Result<bool>::Success(true);
}

core::Result<bool> SettingsProfileCatalog::DeleteProfile(const std::string& profile_name) {
    if (profile_name == "default") {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kPolicyDenied, "Cannot delete default profile"));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = profiles_.find(profile_name);
    if (it == profiles_.end()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kTargetNotFound, "Settings profile not found"));
    }
    profiles_.erase(it);
    if (active_name_ == profile_name) active_name_ = "default";
    return core::Result<bool>::Success(true);
}

std::string SettingsProfileCatalog::ActiveProfileName() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return active_name_;
}

RecoverySettings SettingsProfileCatalog::ActiveSettings() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return profiles_.at(active_name_);
}

std::vector<std::string> SettingsProfileCatalog::ListProfileNames() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> names;
    names.reserve(profiles_.size());
    for (const auto& [name, _] : profiles_) names.push_back(name);
    return names;
}

}  // namespace adamz::customization
