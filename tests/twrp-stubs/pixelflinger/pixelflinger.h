#pragma once

#include <cstdint>

using GGLubyte = unsigned char;

struct GGLSurface {
    std::uint32_t version{0};
    int width{0};
    int height{0};
    int stride{0};
    int format{0};
    GGLubyte* data{nullptr};
};

#define GGL_PIXEL_FORMAT_RGBX_8888 1
#define GGL_PIXEL_FORMAT_RGB_565 2
