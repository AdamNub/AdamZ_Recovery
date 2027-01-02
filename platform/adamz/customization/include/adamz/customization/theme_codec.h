#pragma once

#include <cstddef>
#include <string>

#include "adamz/core/types.h"
#include "adamz/customization/theme_engine.h"

namespace adamz::customization {

constexpr std::size_t kMaxThemeDocumentBytes = 8192;

// Exports a validated ThemeProfile to a bounded, versioned JSON document.
core::Result<std::string> ExportThemeJson(const ThemeProfile& profile);

// Parses a versioned theme JSON document (strict key/type/size checks) and
// enforces ValidateTheme() accessibility and motion invariants before returning.
core::Result<ThemeProfile> ImportThemeJson(const std::string& json);

}  // namespace adamz::customization
