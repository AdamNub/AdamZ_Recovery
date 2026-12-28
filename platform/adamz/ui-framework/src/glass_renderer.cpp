#include "adamz/ui/glass_renderer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace adamz::ui {
namespace {
bool Valid(const GlassRect& r, const GlassSurfaceStyle& s) {
    if (r.x < 0 || r.y < 0 || r.width <= 0 || r.height <= 0 ||
        r.width > 8192 || r.height > 8192) return false;
    const float max_radius = static_cast<float>(std::min(r.width, r.height)) / 2.0F;
    return std::isfinite(s.corner_radius) && s.corner_radius >= 0.0F &&
           s.corner_radius <= max_radius && std::isfinite(s.blur_radius) &&
           s.blur_radius >= 0.0F && s.blur_radius <= 32.0F &&
           s.border_width <= 8 && s.border_width <= static_cast<unsigned>(std::min(r.width, r.height)) &&
           std::isfinite(s.fresnel_strength) && s.fresnel_strength >= 0.0F &&
           s.fresnel_strength <= 1.0F;
}
std::uint8_t ScaleAlpha(std::uint8_t alpha, float scale) {
    return static_cast<std::uint8_t>(std::clamp(
        static_cast<int>(std::lround(static_cast<float>(alpha) * scale)), 0, 255));
}
}  // namespace

bool BlurRgba8888(const std::uint32_t* source, std::uint32_t* destination,
                  int width, int height, unsigned radius) {
    if (!source || !destination || width <= 0 || height <= 0 ||
        width > 4096 || height > 4096 || radius > 16) return false;
    const std::size_t count = static_cast<std::size_t>(width) *
                              static_cast<std::size_t>(height);
    std::vector<std::uint32_t> horizontal(count);
    const auto channel = [](std::uint32_t pixel, unsigned shift) {
        return static_cast<std::uint64_t>((pixel >> shift) & 0xFFU);
    };
    const auto compose = [](const std::uint64_t sums[4], std::uint64_t count) {
        return static_cast<std::uint32_t>((sums[0] / count) |
               ((sums[1] / count) << 8U) | ((sums[2] / count) << 16U) |
               ((sums[3] / count) << 24U));
    };
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            std::uint64_t sums[4]{};
            std::uint64_t samples = 0;
            const int left = std::max(0, x - static_cast<int>(radius));
            const int right = std::min(width - 1, x + static_cast<int>(radius));
            for (int sx = left; sx <= right; ++sx) {
                const auto pixel = source[static_cast<std::size_t>(y) * width + sx];
                for (unsigned c = 0; c < 4; ++c) sums[c] += channel(pixel, c * 8U);
                ++samples;
            }
            horizontal[static_cast<std::size_t>(y) * width + x] = compose(sums, samples);
        }
    }
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            std::uint64_t sums[4]{};
            std::uint64_t samples = 0;
            const int top = std::max(0, y - static_cast<int>(radius));
            const int bottom = std::min(height - 1, y + static_cast<int>(radius));
            for (int sy = top; sy <= bottom; ++sy) {
                const auto pixel = horizontal[static_cast<std::size_t>(sy) * width + x];
                for (unsigned c = 0; c < 4; ++c) sums[c] += channel(pixel, c * 8U);
                ++samples;
            }
            destination[static_cast<std::size_t>(y) * width + x] = compose(sums, samples);
        }
    }
    return true;
}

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
            const float edge_position = rect.height > 1
                ? std::abs((2.0F * static_cast<float>(y) /
                    static_cast<float>(rect.height - 1)) - 1.0F) : 1.0F;
            GlassColor fresnel_edge = style.border;
            fresnel_edge.alpha = ScaleAlpha(style.border.alpha,
                0.72F + 0.28F * style.fresnel_strength * edge_position);
            canvas.FillRect({rect.x + left, rect.y + y, static_cast<int>(bw), 1}, fresnel_edge);
            canvas.FillRect({rect.x + left + width - static_cast<int>(bw),
                             rect.y + y, static_cast<int>(bw), 1}, fresnel_edge);
        }
    }

    if (style.border_width > 0) {
        GlassColor fresnel_rim = style.border;
        fresnel_rim.alpha = ScaleAlpha(style.border.alpha, 0.75F + 0.25F * style.fresnel_strength);
        canvas.FillRect({rect.x + static_cast<int>(radius), rect.y,
                         std::max(0, rect.width - 2 * static_cast<int>(radius)), border_width},
                        fresnel_rim);
        canvas.FillRect({rect.x + static_cast<int>(radius), rect.y + rect.height - border_width,
                         std::max(0, rect.width - 2 * static_cast<int>(radius)), border_width},
                        fresnel_rim);
    }

    // Specular top edge and a faint lower edge provide the glass cue.
    const int highlight_height = std::max(1, std::min(3, rect.height / 16));
    GlassColor highlight = style.highlight;
    highlight.alpha = ScaleAlpha(highlight.alpha, 0.65F + 0.35F * style.fresnel_strength);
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
