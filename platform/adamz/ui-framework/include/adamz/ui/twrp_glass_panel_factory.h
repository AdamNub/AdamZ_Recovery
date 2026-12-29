#pragma once
#include <string>
namespace rapidxml { template<class Ch> class xml_node; }
class GUIObject;
class RenderObject;
namespace adamz::ui { class WorkflowSubmissionAdapter; }
namespace adamz::workflows { struct WorkflowStartResult; }
struct TwrpGlassPanelHandles {
    GUIObject* object{nullptr};
    RenderObject* render{nullptr};
};
TwrpGlassPanelHandles CreateTwrpGlassPanel(rapidxml::xml_node<char>* node);

void ResetTwrpGlassFrameCapture();

bool DispatchTwrpWorkflow(const std::string& action_id);
void ConfigureTwrpWorkflowSubmission(adamz::ui::WorkflowSubmissionAdapter* adapter);
bool SubmitTwrpWorkflow(const std::string& action_id,
                        adamz::workflows::WorkflowStartResult* result);
