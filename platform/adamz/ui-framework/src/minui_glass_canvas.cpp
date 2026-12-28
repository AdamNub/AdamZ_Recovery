#include "adamz/ui/glass_renderer.h"
#include "adamz/ui/minui_glass_canvas.h"
#include <memory>
#include "minuitwrp/minui.h"

namespace adamz::ui {

// Adapter for the pinned TWRP minui framebuffer renderer. minui has no
// framebuffer sampling/shader API, so backdrop blur deliberately falls back.
class MinuiGlassCanvas final : public IGlassCanvas {
public:
    bool DrawBackdropBlur(const GlassRect&, float) override { return false; }
    void FillRect(const GlassRect& rect, GlassColor color) override {
        if (rect.width <= 0 || rect.height <= 0) return;
        gr_color(color.red, color.green, color.blue, color.alpha);
        gr_fill(rect.x, rect.y, rect.width, rect.height);
    }
};

}  // namespace adamz::ui
