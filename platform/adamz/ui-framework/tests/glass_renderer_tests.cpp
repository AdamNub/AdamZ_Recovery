#include "adamz/ui/glass_renderer.h"

#include <cstdlib>
#include <iostream>
#include <vector>

using namespace adamz::ui;
namespace {
void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
class Canvas final : public IGlassCanvas {
public:
    bool DrawBackdropBlur(const GlassRect&, float radius) override {
        ++blur_calls; return supports_blur && radius > 0.0F;
    }
    void FillRect(const GlassRect& rect, GlassColor color) override {
        if (rect.width > 0 && rect.height > 0) {
            rectangles.push_back(rect);
            colors.push_back(color);
        }
    }
    bool supports_blur{false};
    int blur_calls{0};
    std::vector<GlassRect> rectangles;
    std::vector<GlassColor> colors;
};
}
int main() {
    GlassComponentRenderer renderer;
    Canvas minui;
    GlassSurfaceStyle style;
    const auto fallback = renderer.DrawSurface(minui, {12, 24, 320, 180}, style);
    Check(fallback == GlassRenderResult::kTranslucentFallback,
          "minui renderer selects translucent fallback without blur");
    Check(minui.blur_calls == 1 && minui.rectangles.size() > 100,
          "surface draws layered shadow, rounded body and highlights");
    Check(minui.rectangles.front().x < 12, "shadow extends beyond the surface bounds");

    Canvas gpu;
    gpu.supports_blur = true;
    Check(renderer.DrawSurface(gpu, {0, 0, 200, 100}, style) ==
          GlassRenderResult::kBackdropBlur, "capable renderer uses backdrop blur");

    Canvas invalid;
    Check(renderer.DrawSurface(invalid, {-1, 0, 100, 100}, style) ==
          GlassRenderResult::kInvalid, "negative placement rejected");
    style.corner_radius = 1000.0F;
    Check(renderer.DrawSurface(invalid, {0, 0, 100, 100}, style) ==
          GlassRenderResult::kInvalid, "oversized radius rejected");
    style.corner_radius = 16.0F;
    style.blur_radius = 100.0F;
    Check(renderer.DrawSurface(invalid, {0, 0, 100, 100}, style) ==
          GlassRenderResult::kInvalid, "unbounded blur radius rejected");
    std::cout << "All glass renderer tests passed\n";
}
