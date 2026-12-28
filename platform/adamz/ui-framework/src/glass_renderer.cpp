#include "adamz/ui/glass_renderer.h"

#include <algorithm>
#include <cmath>

namespace adamz::ui {
namespace {
bool Valid(const GlassRect& r, const GlassSurfaceStyle& s) {
    if (r.x < 0 || r.y < 0 || r.width <= 0 || r.height <= 0 ||
        r.width > 8192 || r.height > 8192) return false;
    const float max_radius = static_cast<float>(std::min(r.width, r.height)) / 2.0F;
    return std::isfinite(s.corner_radius) && s.corner_radius >= 0.0F &&
           s.corner_radius <= max_radius && std::isfinite(s.blur_radius) &&
           s.blur_radius >= 0.0F && s.blur_radius <= 32.0F &&
           s.border_width <= 8 && s.border_width <= static_cast<unsigned>(std::min(r.width, r.height));
}
std::uint8_t ScaleAlpha(std::uint8_t alpha, float scale) {
    return static_cast<std::uint8_t>(std::clamp(
        static_cast<int>(std::lround(static_cast<float>(alpha) * scale)), 0, 255));
}
}  // namespace

GlassRenderResult GlassComponentRenderer::DrawSurface(
    IGlassCanvas& canvas, const GlassRect& rect, const GlassSurfaceStyle& style) const {
    if (!Valid(rect, style)) return GlassRenderResult::kInvalid;
    const bool blurred = style.blur_radius > 0.0F &&
                         canvas.DrawBackdropBlur(rect, style.blur_radius);

    // A few low-alpha offsets create depth without requiring GPU shaders.
    for (int layer = 3; layer >= 1; --layer) {
        const int spread = layer * 2;
        const int shadow_x = std::max(0, rect.x - spread);
        const int shadow_y = std::max(0, rect.y + spread);
        const int shadow_right = rect.x + rect.width + spread;
        const int shadow_bottom = rect.y + rect.height + spread;
        GlassRect shadow{shadow_x, shadow_y, shadow_right - shadow_x,
                         shadow_bottom - shadow_y};
        GlassColor color = style.shadow;
        color.alpha = ScaleAlpha(color.alpha, static_cast<float>(4 - layer) / 4.0F);
        canvas.FillRect(shadow, color);
    }

    const float radius = style.corner_radius;
    const int border_width = static_cast<int>(style.border_width);
    for (int y = 0; y < rect.height; ++y) {
        float inset = 0.0F;
        if (radius > 0.0F && static_cast<float>(y) < radius) {
            const float dy = radius - static_cast<float>(y) - 0.5F;
            inset = radius - std::sqrt(std::max(0.0F, radius * radius - dy * dy));
        } else if (radius > 0.0F && static_cast<float>(rect.height - y - 1) < radius) {
            const float dy = radius - static_cast<float>(rect.height - y - 1) - 0.5F;
            inset = radius - std::sqrt(std::max(0.0F, radius * radius - dy * dy));
        }
        const int left = static_cast<int>(std::ceil(inset));
        const int width = rect.width - left * 2;
        if (width <= 0) continue;
        const float gradient = 1.0F - 0.12F *
            (static_cast<float>(y) / static_cast<float>(std::max(1, rect.height - 1)));
        GlassColor tint = style.tint;
        tint.alpha = ScaleAlpha(tint.alpha, gradient);
        canvas.FillRect({rect.x + left, rect.y + y, width, 1}, tint);

        if (style.border_width > 0) {
            const unsigned bw = std::min<unsigned>(style.border_width,
                static_cast<unsigned>(std::max(1, width / 2)));
            canvas.FillRect({rect.x + left, rect.y + y, static_cast<int>(bw), 1}, style.border);
            canvas.FillRect({rect.x + left + width - static_cast<int>(bw),
                             rect.y + y, static_cast<int>(bw), 1}, style.border);
        }
    }

    if (style.border_width > 0) {
        canvas.FillRect({rect.x + static_cast<int>(radius), rect.y,
                         std::max(0, rect.width - 2 * static_cast<int>(radius)), border_width},
                        style.border);
        canvas.FillRect({rect.x + static_cast<int>(radius), rect.y + rect.height - border_width,
                         std::max(0, rect.width - 2 * static_cast<int>(radius)), border_width},
                        style.border);
    }

    // Specular top edge and a faint lower edge provide the glass cue.
    const int highlight_height = std::max(1, std::min(3, rect.height / 16));
    GlassColor highlight = style.highlight;
    canvas.FillRect({rect.x + static_cast<int>(radius), rect.y + border_width,
                     std::max(0, rect.width - 2 * static_cast<int>(radius)),
                     highlight_height}, highlight);
    if (!style.reduce_motion) {
        GlassColor lower = style.border;
        lower.alpha = ScaleAlpha(lower.alpha, 0.35F);
        canvas.FillRect({rect.x + static_cast<int>(radius), rect.y + rect.height - 2,
                         std::max(0, rect.width - 2 * static_cast<int>(radius)), 1}, lower);
    }
    return blurred ? GlassRenderResult::kBackdropBlur :
                     GlassRenderResult::kTranslucentFallback;
}

}  // namespace adamz::ui
