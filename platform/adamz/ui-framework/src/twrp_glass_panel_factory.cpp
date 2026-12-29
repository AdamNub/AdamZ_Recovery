#include "adamz/ui/twrp_glass_panel_factory.h"

#include "adamz/ui/glass_renderer.h"
#include "adamz/ui/minui_glass_canvas.h"
#include "adamz/ui/workflow_screens.h"
#include "objects.hpp"
#include "pages.hpp"

#include <memory>
#include <atomic>
#include <utility>

namespace {
std::atomic<adamz::ui::WorkflowSubmissionAdapter*> g_submission_adapter{nullptr};
using rapidxml::xml_node;

adamz::ui::GlassColor ToGlassColor(const COLOR& color) {
    return {color.red, color.green, color.blue, color.alpha};
}

class TwrpWorkflowNavigator final : public adamz::ui::IWorkflowScreenNavigator {
public:
    bool Open(const adamz::ui::WorkflowScreenModel& screen) override {
        using adamz::workflows::WorkflowKind;
        const char* page = nullptr;
        switch (screen.kind) {
            case WorkflowKind::kInspectPackage:
            case WorkflowKind::kInstallPackage: page = "install"; break;
            case WorkflowKind::kCreateBackup: page = "backup"; break;
            case WorkflowKind::kRestoreBackup: page = "restore"; break;
            case WorkflowKind::kWipePartition: page = "wipe"; break;
            case WorkflowKind::kMountPartition:
            case WorkflowKind::kUnmountPartition:
            case WorkflowKind::kStartMtp:
            case WorkflowKind::kStopMtp: page = "mount"; break;
            case WorkflowKind::kBrowseFiles:
            case WorkflowKind::kCopyFile:
            case WorkflowKind::kMoveFile:
            case WorkflowKind::kDeleteFile:
            case WorkflowKind::kCreateDirectory:
            case WorkflowKind::kInspectArchive: page = "filemanagerlist"; break;
            case WorkflowKind::kCreateArchive:
            case WorkflowKind::kExtractArchive: page = "advanced"; break;
            case WorkflowKind::kReadRecoveryLogs: page = "copylog"; break;
            case WorkflowKind::kAdbSideload: page = "sideload"; break;
            case WorkflowKind::kReboot: page = "reboot"; break;
        }
        return page != nullptr && PageManager::ChangePage(page) == 0;
    }
};

class TwrpGlassPanel final : public GUIObject, public RenderObject {
public:
    explicit TwrpGlassPanel(xml_node<>* node)
        : GUIObject(node), canvas_(adamz::ui::CreateMinuiGlassCanvas()) {
        LoadPlacement(FindNode(node, "placement"), &mRenderX, &mRenderY,
                      &mRenderW, &mRenderH);
        style_.tint = ToGlassColor(LoadAttrColor(node, "tint", COLOR(25, 32, 49, 176)));
        style_.border = ToGlassColor(LoadAttrColor(node, "border", COLOR(160, 184, 255, 112)));
        style_.highlight = ToGlassColor(LoadAttrColor(node, "highlight", COLOR(255, 255, 255, 76)));
        style_.shadow = ToGlassColor(LoadAttrColor(node, "shadow", COLOR(0, 0, 0, 72)));
        style_.corner_radius = static_cast<float>(LoadAttrInt(node, "radius", 18));
        style_.blur_radius = static_cast<float>(LoadAttrInt(node, "blur", 12));
        const int border = LoadAttrInt(node, "border_width", 1);
        style_.border_width = border < 0 ? 9U : static_cast<unsigned>(border);
        style_.reduce_motion = LoadAttrInt(node, "reduce_motion", 0) != 0;
    }

    int Render() override {
        if (!isConditionTrue()) return 0;
        if (!canvas_) return -1;
        const auto result = renderer_.DrawSurface(
            *canvas_, {mRenderX, mRenderY, mRenderW, mRenderH}, style_);
        return result == adamz::ui::GlassRenderResult::kInvalid ? -1 : 0;
    }

private:
    adamz::ui::GlassComponentRenderer renderer_;
    adamz::ui::GlassSurfaceStyle style_;
    std::unique_ptr<adamz::ui::IGlassCanvas> canvas_;
};
}  // namespace

TwrpGlassPanelHandles CreateTwrpGlassPanel(rapidxml::xml_node<>* node) {
    auto* panel = new TwrpGlassPanel(node);
    return {panel, panel};
}

bool DispatchTwrpWorkflow(const std::string& action_id) {
    static adamz::ui::WorkflowScreenPresenter presenter;
    static TwrpWorkflowNavigator navigator;
    static adamz::ui::CoreWorkflowActionDispatcher dispatcher(presenter, navigator);
    return dispatcher.DispatchActionId(action_id);
}

void ConfigureTwrpWorkflowSubmission(
    adamz::ui::WorkflowSubmissionAdapter* adapter) {
    g_submission_adapter.store(adapter, std::memory_order_release);
}

bool BindTwrpWorkflowSubmission(
    adamz::ui::WorkflowSubmissionAdapter* adapter) {
    if (adapter == nullptr) return false;
    adamz::ui::WorkflowSubmissionAdapter* expected = nullptr;
    return g_submission_adapter.compare_exchange_strong(
        expected, adapter, std::memory_order_acq_rel);
}

void UnbindTwrpWorkflowSubmission(
    adamz::ui::WorkflowSubmissionAdapter* adapter) {
    if (adapter == nullptr) return;
    auto* expected = adapter;
    g_submission_adapter.compare_exchange_strong(
        expected, nullptr, std::memory_order_acq_rel);
}

TwrpWorkflowRuntimeBinding::TwrpWorkflowRuntimeBinding(
    adamz::ui::CoreWorkflowRuntime& runtime)
    : adapter_(&runtime.submission_adapter()),
      valid_(BindTwrpWorkflowSubmission(adapter_)) {}

TwrpWorkflowRuntimeBinding::~TwrpWorkflowRuntimeBinding() {
    if (valid_) UnbindTwrpWorkflowSubmission(adapter_);
}

bool SubmitTwrpWorkflow(
    const std::string& action_id,
    adamz::workflows::WorkflowStartResult* result) {
    auto* adapter = g_submission_adapter.load(std::memory_order_acquire);
    if (!adapter) return false;
    adamz::workflows::WorkflowStartResult candidate;
    if (!adapter->SubmitActionId(action_id, candidate)) return false;
    if (result) *result = std::move(candidate);
    return true;
}
