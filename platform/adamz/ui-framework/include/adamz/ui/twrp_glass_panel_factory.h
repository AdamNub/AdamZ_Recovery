#pragma once
#include <string>
namespace rapidxml { template<class Ch> class xml_node; }
class GUIObject;
class RenderObject;
struct TwrpGlassPanelHandles {
    GUIObject* object{nullptr};
    RenderObject* render{nullptr};
};
TwrpGlassPanelHandles CreateTwrpGlassPanel(rapidxml::xml_node<char>* node);

void ResetTwrpGlassFrameCapture();

bool DispatchTwrpWorkflow(const std::string& action_id);
