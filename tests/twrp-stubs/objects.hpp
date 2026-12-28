#pragma once

#include <cstdint>
#include "adamz/ui/twrp_glass_panel_factory.h"

namespace rapidxml { template<class Ch = char> class xml_node {}; }

struct COLOR {
    std::uint8_t red{0}, green{0}, blue{0}, alpha{255};
    COLOR() = default;
    COLOR(int r, int g, int b, int a)
        : red(static_cast<std::uint8_t>(r)), green(static_cast<std::uint8_t>(g)),
          blue(static_cast<std::uint8_t>(b)), alpha(static_cast<std::uint8_t>(a)) {}
};

class GUIObject {
public:
    explicit GUIObject(rapidxml::xml_node<char>*) {}
    virtual ~GUIObject() = default;
    bool isConditionTrue() const { return true; }
};

class RenderObject {
public:
    virtual ~RenderObject() = default;
    virtual int Render() = 0;
protected:
    int mRenderX{0}, mRenderY{0}, mRenderW{0}, mRenderH{0};
};

rapidxml::xml_node<char>* FindNode(rapidxml::xml_node<char>*, const char*);
void LoadPlacement(rapidxml::xml_node<char>*, int*, int*, int*, int*);
COLOR LoadAttrColor(rapidxml::xml_node<char>*, const char*, COLOR);
int LoadAttrInt(rapidxml::xml_node<char>*, const char*, int);
