#include "adamz/ui/glass_renderer.h"
#include "adamz/ui/minui_glass_canvas.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include <linux/types.h>
#include <pixelflinger/pixelflinger.h>
#include "minuitwrp/minui.h"

extern unsigned int gr_rotation;

namespace {
gr_surface g_frame_capture = nullptr;

void ResetFrameCapture() {
    if (g_frame_capture != nullptr) {
        gr_free_surface(g_frame_capture);
        g_frame_capture = nullptr;
    }
}

std::uint32_t ReadRgba(const GGLSurface& surface, int x, int y) {
    const std::size_t offset = static_cast<std::size_t>(y) *
                               static_cast<std::size_t>(surface.stride) +
                               static_cast<std::size_t>(x);
    if (surface.format == GGL_PIXEL_FORMAT_RGBX_8888) {
        return reinterpret_cast<const std::uint32_t*>(surface.data)[offset];
    }
    const auto pixel = reinterpret_cast<const std::uint16_t*>(surface.data)[offset];
    const std::uint32_t red = ((pixel >> 11U) & 0x1FU) * 255U / 31U;
    const std::uint32_t green = ((pixel >> 5U) & 0x3FU) * 255U / 63U;
    const std::uint32_t blue = (pixel & 0x1FU) * 255U / 31U;
    return red | (green << 8U) | (blue << 16U) | 0xFF000000U;
}

void WriteRgba(GGLSurface& surface, int x, int y, std::uint32_t rgba) {
    const std::size_t offset = static_cast<std::size_t>(y) *
                               static_cast<std::size_t>(surface.stride) +
                               static_cast<std::size_t>(x);
    if (surface.format == GGL_PIXEL_FORMAT_RGBX_8888) {
        reinterpret_cast<std::uint32_t*>(surface.data)[offset] = rgba | 0xFF000000U;
        return;
    }
    const std::uint32_t red = rgba & 0xFFU;
    const std::uint32_t green = (rgba >> 8U) & 0xFFU;
    const std::uint32_t blue = (rgba >> 16U) & 0xFFU;
    const auto pixel = static_cast<std::uint16_t>(((red * 31U / 255U) << 11U) |
                      ((green * 63U / 255U) << 5U) | (blue * 31U / 255U));
    reinterpret_cast<std::uint16_t*>(surface.data)[offset] = pixel;
}

std::uint32_t Mix(std::uint32_t a, std::uint32_t b, float t) {
    std::uint32_t out = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        const float av = static_cast<float>((a >> shift) & 0xFFU);
        const float bv = static_cast<float>((b >> shift) & 0xFFU);
        const auto value = static_cast<std::uint32_t>(std::clamp(
            static_cast<int>(std::lround(av + (bv - av) * t)), 0, 255));
        out |= value << shift;
    }
    return out;
}

std::uint32_t Bilinear(const std::vector<std::uint32_t>& pixels,
                       int width, int height, float x, float y) {
    x = std::clamp(x, 0.0F, static_cast<float>(width - 1));
    y = std::clamp(y, 0.0F, static_cast<float>(height - 1));
    const int x0 = static_cast<int>(std::floor(x));
    const int y0 = static_cast<int>(std::floor(y));
    const int x1 = std::min(width - 1, x0 + 1);
    const int y1 = std::min(height - 1, y0 + 1);
    const float tx = x - static_cast<float>(x0);
    const float ty = y - static_cast<float>(y0);
    const auto at = [&pixels, width](int px, int py) {
        return pixels[static_cast<std::size_t>(py) * width + px];
    };
    const auto top = Mix(at(x0, y0), at(x1, y0), tx);
    const auto bottom = Mix(at(x0, y1), at(x1, y1), tx);
    return Mix(top, bottom, ty);
}

bool BlurPanel(const adamz::ui::GlassRect& rect, float radius) {
    if (radius <= 0.0F || !std::isfinite(radius)) return false;
    if (g_frame_capture == nullptr && gr_get_surface(&g_frame_capture) != 0) return false;
    if (g_frame_capture == nullptr) return false;
    auto& surface = *static_cast<GGLSurface*>(g_frame_capture);
    if (surface.data == nullptr || surface.width <= 0 || surface.height <= 0 ||
        surface.stride < surface.width) return false;
    const bool rgbx = surface.format == GGL_PIXEL_FORMAT_RGBX_8888;
    const bool rgb565 = surface.format == GGL_PIXEL_FORMAT_RGB_565;
    if (!rgbx && !rgb565) return false;
    if (gr_rotation != 0 && rgb565) return false;

    const int x0 = ROTATION_X_DISP(rect.x, rect.y, surface.width);
    const int y0 = ROTATION_Y_DISP(rect.x, rect.y, surface.height);
    const int x1 = ROTATION_X_DISP(rect.x + rect.width, rect.y + rect.height, surface.width);
    const int y1 = ROTATION_Y_DISP(rect.x + rect.width, rect.y + rect.height, surface.height);
    const int panel_left = std::clamp(std::min(x0, x1), 0, surface.width);
    const int panel_top = std::clamp(std::min(y0, y1), 0, surface.height);
    const int panel_right = std::clamp(std::max(x0, x1), 0, surface.width);
    const int panel_bottom = std::clamp(std::max(y0, y1), 0, surface.height);
    if (panel_right <= panel_left || panel_bottom <= panel_top) return false;

    constexpr int kDownsample = 4;
    const int padding = std::clamp(static_cast<int>(std::ceil(radius * 2.0F)), 4, 64);
    const int left = std::max(0, panel_left - padding);
    const int top = std::max(0, panel_top - padding);
    const int right = std::min(surface.width, panel_right + padding);
    const int bottom = std::min(surface.height, panel_bottom + padding);
    const int region_width = right - left;
    const int region_height = bottom - top;
    const int low_width = (region_width + kDownsample - 1) / kDownsample;
    const int low_height = (region_height + kDownsample - 1) / kDownsample;
    if (low_width <= 0 || low_height <= 0 ||
        static_cast<std::uint64_t>(low_width) * low_height > 262144U) return false;

    std::vector<std::uint32_t> low(static_cast<std::size_t>(low_width) * low_height);
    std::vector<std::uint32_t> blurred(low.size());
    for (int ly = 0; ly < low_height; ++ly) {
        for (int lx = 0; lx < low_width; ++lx) {
            std::uint64_t sums[4]{};
            std::uint64_t samples = 0;
            const int sx0 = left + lx * kDownsample;
            const int sy0 = top + ly * kDownsample;
            for (int sy = sy0; sy < std::min(bottom, sy0 + kDownsample); ++sy) {
                for (int sx = sx0; sx < std::min(right, sx0 + kDownsample); ++sx) {
                    const auto pixel = ReadRgba(surface, sx, sy);
                    for (unsigned c = 0; c < 4; ++c) sums[c] += (pixel >> (c * 8U)) & 0xFFU;
                    ++samples;
                }
            }
            low[static_cast<std::size_t>(ly) * low_width + lx] =
                static_cast<std::uint32_t>((sums[0] / samples) |
                ((sums[1] / samples) << 8U) | ((sums[2] / samples) << 16U) |
                ((sums[3] / samples) << 24U));
        }
    }
    const unsigned low_radius = static_cast<unsigned>(std::clamp(
        static_cast<int>(std::lround(radius / static_cast<float>(kDownsample))), 1, 8));
    if (!adamz::ui::BlurRgba8888(low.data(), blurred.data(), low_width, low_height, low_radius))
        return false;

    const float center_x = (static_cast<float>(panel_left) + panel_right) * 0.5F;
    const float center_y = (static_cast<float>(panel_top) + panel_bottom) * 0.5F;
    const float half_width = std::max(1.0F, static_cast<float>(panel_right - panel_left) * 0.5F);
    const float half_height = std::max(1.0F, static_cast<float>(panel_bottom - panel_top) * 0.5F);
    for (int y = panel_top; y < panel_bottom; ++y) {
        const float ly = (static_cast<float>(y - top) + 0.5F) /
                         static_cast<float>(kDownsample) - 0.5F;
        for (int x = panel_left; x < panel_right; ++x) {
            const float lx = (static_cast<float>(x - left) + 0.5F) /
                             static_cast<float>(kDownsample) - 0.5F;
            const float nx = (static_cast<float>(x) - center_x) / half_width;
            const float ny = (static_cast<float>(y) - center_y) / half_height;
            const float dispersion = 0.45F * std::clamp(std::sqrt(nx * nx + ny * ny), 0.0F, 1.0F);
            const auto red = Bilinear(blurred, low_width, low_height,
                                      lx + nx * dispersion, ly + ny * dispersion);
            const auto green = Bilinear(blurred, low_width, low_height, lx, ly);
            const auto blue = Bilinear(blurred, low_width, low_height,
                                       lx - nx * dispersion, ly - ny * dispersion);
            const std::uint32_t chromatic = (red & 0x000000FFU) |
                (green & 0x0000FF00U) | (blue & 0x00FF0000U) | 0xFF000000U;
            WriteRgba(surface, x, y, chromatic);
        }
    }
    gr_blit(g_frame_capture, rect.x, rect.y, rect.width, rect.height, rect.x, rect.y);
    return true;
}
}  // namespace

namespace adamz::ui {
class MinuiGlassCanvas final : public IGlassCanvas {
public:
    bool DrawBackdropBlur(const GlassRect& rect, float radius) override {
        return BlurPanel(rect, radius);
    }
    void FillRect(const GlassRect& rect, GlassColor color) override {
        if (rect.width <= 0 || rect.height <= 0) return;
        gr_color(color.red, color.green, color.blue, color.alpha);
        gr_fill(rect.x, rect.y, rect.width, rect.height);
    }
};

std::unique_ptr<IGlassCanvas> CreateMinuiGlassCanvas() {
    return std::make_unique<MinuiGlassCanvas>();
}
}  // namespace adamz::ui

void ResetTwrpGlassFrameCapture() {
    ResetFrameCapture();
}
