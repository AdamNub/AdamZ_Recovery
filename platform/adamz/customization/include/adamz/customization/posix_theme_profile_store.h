#pragma once
#include <string>
#include "adamz/customization/theme_engine.h"

namespace adamz::customization {

// Atomic, bounded POSIX persistence for recovery environments. The caller
// chooses a private settings path on a persistent, mounted filesystem.
class PosixThemeProfileStore final : public IThemeProfileStore {
public:
 explicit PosixThemeProfileStore(std::string path);
 bool Load(ThemeProfile& profile) override;
 bool Save(const ThemeProfile& profile) override;
 const std::string& Path() const noexcept;
private:
 std::string path_;
};

}  // namespace adamz::customization
