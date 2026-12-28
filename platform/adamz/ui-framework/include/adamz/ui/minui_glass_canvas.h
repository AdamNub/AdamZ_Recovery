#pragma once
#include <memory>
#include "adamz/ui/glass_renderer.h"

namespace adamz::ui {
// Construct only in the TWRP recovery process after minui has initialized.
std::unique_ptr<IGlassCanvas> CreateMinuiGlassCanvas();
}  // namespace adamz::ui
