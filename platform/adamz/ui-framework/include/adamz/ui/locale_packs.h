#pragma once

#include "adamz/ui/localization.h"

namespace adamz::ui {

// Registers curated, ASCII-safe starter translations (for compatibility with
// bitmap recovery fonts) across Spanish ("es"), German ("de"), French ("fr"),
// and Hinglish ("hi-Latn") into the provided LocalizationCatalog.
core::Result<bool> RegisterBuiltinLocalePacks(LocalizationCatalog& catalog);

}  // namespace adamz::ui
