#pragma once

#include <cstdint>

namespace adamz::ui {

struct GlassRect { int x{0}, y{0}, width{0}, height{0}; };
struct GlassColor { std::uint8_t red{0}, green{0}, blue{0}, alpha{255}; };

struct GlassSurfaceStyle {
    GlassColor tint{25, 32, 49, 176};
    GlassColor border{160, 184, 255, 112};
    GlassColor highlight{255, 255, 255, 76};
    GlassColor shadow{0, 0, 0, 72};
    float corner_radius{18.0F};
    float blur_radius{12.0F};
    unsigned border_width{1};
    float fresnel_strength{0.35F};
    bool reduce_motion{false};
};

enum class GlassRenderResult { kInvalid, kTranslucentFallback, kBackdropBlur };

class IGlassCanvas {
public:
    virtual ~IGlassCanvas() = default;
    virtual bool DrawBackdropBlur(const GlassRect& rect, float radius) = 0;
    virtual void FillRect(const GlassRect& rect, GlassColor color) = 0;
};

// Separable box blur for RGBA8888 pixels. Returns false for invalid bounds.
bool BlurRgba8888(const std::uint32_t* source, std::uint32_t* destination,
                  int width, int height, unsigned radius);

class GlassComponentRenderer {
public:
    // Uses a real backdrop blur only when the canvas supports it. Recovery
    // minui uses bounded software blur when its framebuffer format supports it.
    GlassRenderResult DrawSurface(IGlassCanvas& canvas, const GlassRect& rect,
                                  const GlassSurfaceStyle& style) const;
};

}  // namespace adamz::ui
