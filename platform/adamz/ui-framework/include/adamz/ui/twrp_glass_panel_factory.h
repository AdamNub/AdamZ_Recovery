#pragma once
#include <string>
namespace rapidxml { template<class Ch> class xml_node; }
class GUIObject;
class RenderObject;
namespace adamz::ui { class WorkflowSubmissionAdapter; class CoreWorkflowRuntime; }
namespace adamz::workflows { struct WorkflowStartResult; }
struct TwrpGlassPanelHandles {
    GUIObject* object{nullptr};
    RenderObject* render{nullptr};
};
TwrpGlassPanelHandles CreateTwrpGlassPanel(rapidxml::xml_node<char>* node);

void ResetTwrpGlassFrameCapture();

bool DispatchTwrpWorkflow(const std::string& action_id);
void ConfigureTwrpWorkflowSubmission(adamz::ui::WorkflowSubmissionAdapter* adapter);
bool BindTwrpWorkflowSubmission(adamz::ui::WorkflowSubmissionAdapter* adapter);
void UnbindTwrpWorkflowSubmission(adamz::ui::WorkflowSubmissionAdapter* adapter);

// RAII binding; the CoreWorkflowRuntime must outlive this binding.
class TwrpWorkflowRuntimeBinding final {
public:
    explicit TwrpWorkflowRuntimeBinding(adamz::ui::CoreWorkflowRuntime& runtime);
    ~TwrpWorkflowRuntimeBinding();
    TwrpWorkflowRuntimeBinding(const TwrpWorkflowRuntimeBinding&) = delete;
    TwrpWorkflowRuntimeBinding& operator=(const TwrpWorkflowRuntimeBinding&) = delete;
    bool valid() const { return valid_; }
private:
    adamz::ui::WorkflowSubmissionAdapter* adapter_{nullptr};
    bool valid_{false};
};
bool SubmitTwrpWorkflow(const std::string& action_id,
                        adamz::workflows::WorkflowStartResult* result);
