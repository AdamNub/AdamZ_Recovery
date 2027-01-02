#include "adamz/ui/workflow_screens.h"

#include <cstdlib>
#include <iostream>
#include <string>

using namespace adamz::ui;
using namespace adamz::workflows;
namespace {
void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
class Navigator final : public IWorkflowScreenNavigator {
public:
    bool Open(const WorkflowScreenModel& value) override { ++calls; last = value; return accept; }
    bool accept{true};
    int calls{0};
    WorkflowScreenModel last{};
};
class SubmissionInput final : public IWorkflowSubmissionInput {
public:
    bool BuildRequest(WorkflowKind kind, WorkflowRequest& out) override {
        if (!build_ok) return false;
        out = kind == WorkflowKind::kInspectPackage
            ? WorkflowRequest{kind, "", "storage:package", "", ""}
            : WorkflowRequest{kind, "partition:data", "", "", ""};
        return true;
    }
    bool LocalConfirmationGranted(WorkflowKind) override { return confirmed; }
    std::string ScopedApprovalReference(WorkflowKind) override { return approval; }
    bool build_ok{true};
    bool confirmed{false};
    std::string approval;
};
class SubmissionObserver final : public IWorkflowSubmissionObserver {
public:
    void OnSubmitted(const WorkflowScreenModel& value,
                     const WorkflowStartResult& result) override {
        ++calls; last_screen = value; last_result = result;
    }
    int calls{0};
    WorkflowScreenModel last_screen{};
    WorkflowStartResult last_result{};
};
class Backend final : public IRecoveryWorkflowBackend {
public:
    bool QueryVerifiedDeviceContext(VerifiedDeviceContext& out) override {
        out = {true, "test-device", 4}; return true;
    }
    bool Preflight(const WorkflowRequest&, const VerifiedDeviceContext&,
                   WorkflowPreflight& out) override {
        out = {true, "test-device", 4, "evidence:ui", {}, {}}; return true;
    }
    bool Submit(const WorkflowRequest&, const WorkflowPreflight&,
                const std::string&, WorkflowSubmission& out) override {
        out = {true, "ui-operation-1"}; return true;
    }
    bool QueryProgress(const std::string& id, WorkflowProgress& out) override {
        out = {id, 25, 100, "copying", WorkflowOutcome::kInProgress, "Processing"};
        return true;
    }
    bool RequestCancellation(const std::string& id) override {
        cancelled = id; return true;
    }
    std::string cancelled;
};
}
int main() {
    WorkflowScreenPresenter presenter;
    Navigator navigator;
    CoreWorkflowActionDispatcher dispatcher(presenter, navigator);
    const WorkflowKind kinds[] = {
        WorkflowKind::kInspectPackage, WorkflowKind::kInstallPackage,
        WorkflowKind::kCreateBackup, WorkflowKind::kRestoreBackup,
        WorkflowKind::kWipePartition, WorkflowKind::kMountPartition,
        WorkflowKind::kUnmountPartition, WorkflowKind::kBrowseFiles,
        WorkflowKind::kCopyFile, WorkflowKind::kMoveFile, WorkflowKind::kDeleteFile,
        WorkflowKind::kCreateDirectory, WorkflowKind::kInspectArchive,
        WorkflowKind::kCreateArchive, WorkflowKind::kExtractArchive,
        WorkflowKind::kReadRecoveryLogs, WorkflowKind::kAdbSideload,
        WorkflowKind::kStartMtp, WorkflowKind::kStopMtp, WorkflowKind::kReboot
    };
    for (const auto kind : kinds) {
        const auto screen = presenter.Describe(kind);
        Check(!screen.title.empty() && !screen.description.empty() &&
              !screen.primary_action.empty(), "every workflow has a usable screen model");
        const bool mutating = RiskFor(kind) != WorkflowRisk::kReadOnly;
        Check(screen.requires_local_confirmation == mutating &&
              screen.requires_scoped_approval == mutating,
              "screen confirmation requirements derive from workflow risk");
    }

    Check(dispatcher.DispatchActionId("wipe") &&
          navigator.last.kind == WorkflowKind::kWipePartition,
          "trusted dashboard action ID resolves through Core mapping");
    Check(!dispatcher.DispatchActionId("unrecognized"),
          "unrecognized action ID fails closed");
    Check(dispatcher.Dispatch({"wipe", "wipe", "partition.wipe", ActionRisk::kCritical}) &&
          navigator.last.kind == WorkflowKind::kWipePartition,
          "dashboard dispatch opens the typed Core wipe screen");
    Check(!dispatcher.Dispatch({"wipe", "wipe", "partition.wipe", ActionRisk::kReadOnly}),
          "dashboard cannot downgrade a critical workflow risk");
    Check(!dispatcher.Dispatch({"wipe", "wipe", "storage.read", ActionRisk::kCritical}),
          "dashboard cannot substitute another capability");
    Check(!dispatcher.Dispatch({"unknown", "inspect", "package.inspect", ActionRisk::kReadOnly}),
          "unknown dashboard actions are rejected");
    struct ActionCase {
        const char* id;
        const char* operation;
        const char* capability;
        ActionRisk risk;
        WorkflowKind kind;
    };
    const ActionCase cases[] = {
        {"inspect","inspect","package.inspect",ActionRisk::kReadOnly,WorkflowKind::kInspectPackage},
        {"install","install","package.install",ActionRisk::kMutating,WorkflowKind::kInstallPackage},
        {"backup","backup","backup.create",ActionRisk::kMutating,WorkflowKind::kCreateBackup},
        {"restore","restore","backup.restore",ActionRisk::kMutating,WorkflowKind::kRestoreBackup},
        {"wipe","wipe","partition.wipe",ActionRisk::kCritical,WorkflowKind::kWipePartition},
        {"mount","mount","filesystem.mount",ActionRisk::kMutating,WorkflowKind::kMountPartition},
        {"unmount","unmount","filesystem.mount",ActionRisk::kMutating,WorkflowKind::kUnmountPartition},
        {"files","files","storage.read",ActionRisk::kReadOnly,WorkflowKind::kBrowseFiles},
        {"copy_file","copy_file","storage.write",ActionRisk::kMutating,WorkflowKind::kCopyFile},
        {"move_file","move_file","storage.write",ActionRisk::kMutating,WorkflowKind::kMoveFile},
        {"delete_file","delete_file","storage.write",ActionRisk::kMutating,WorkflowKind::kDeleteFile},
        {"create_directory","create_directory","storage.write",ActionRisk::kMutating,WorkflowKind::kCreateDirectory},
        {"inspect_archive","inspect_archive","storage.read",ActionRisk::kReadOnly,WorkflowKind::kInspectArchive},
        {"create_archive","create_archive","archive.write",ActionRisk::kMutating,WorkflowKind::kCreateArchive},
        {"extract_archive","extract_archive","archive.write",ActionRisk::kMutating,WorkflowKind::kExtractArchive},
        {"logs","logs","logs.read",ActionRisk::kReadOnly,WorkflowKind::kReadRecoveryLogs},
        {"sideload","sideload","adb.sideload",ActionRisk::kMutating,WorkflowKind::kAdbSideload},
        {"mtp_start","mtp_start","mtp.control",ActionRisk::kMutating,WorkflowKind::kStartMtp},
        {"mtp_stop","mtp_stop","mtp.control",ActionRisk::kMutating,WorkflowKind::kStopMtp},
        {"reboot","reboot","device.reboot",ActionRisk::kCritical,WorkflowKind::kReboot},
    };
    for (const auto& item : cases) {
        Check(dispatcher.Dispatch({item.id,item.operation,item.capability,item.risk}),
              "all twenty dashboard actions map to workflow screens");
        Check(navigator.last.kind == item.kind,
              "dashboard action resolves to its exact workflow kind");
    }

    DashboardSnapshot dashboard_snapshot{"Test device", "test-build", 0,
        {{"partition.wipe", true}}};
    QuickAction wipe_action{"wipe", "Wipe", "partition.wipe", "wipe", ActionRisk::kCritical};
    DashboardPresenter dashboard(dispatcher);
    Check(dashboard.Invoke(dashboard_snapshot, wipe_action, true) &&
          navigator.last.kind == WorkflowKind::kWipePartition,
          "dashboard invocation opens Core workflow screen after confirmation");
    Check(!dashboard.Invoke(dashboard_snapshot, wipe_action, false),
          "dashboard blocks unconfirmed critical workflow navigation");

    Backend backend;
    RecoveryWorkflowCoordinator coordinator(backend);
    WorkflowStartResult started;
    const auto inspect_screen = presenter.Describe(WorkflowKind::kInspectPackage);
    WorkflowRequest inspect{WorkflowKind::kInspectPackage, "", "storage:pkg", "", ""};
    Check(presenter.Start(inspect_screen, inspect, false, "", coordinator, started),
          "read-only screen submits through workflow coordinator");
    Check(!presenter.Start(inspect_screen,
          {WorkflowKind::kWipePartition, "partition:data", "", "", ""},
          true, "approval:1", coordinator, started),
          "screen cannot submit a different workflow kind");

    const auto wipe_screen = presenter.Describe(WorkflowKind::kWipePartition);
    WorkflowRequest wipe{WorkflowKind::kWipePartition, "partition:data", "", "", ""};
    Check(!presenter.Start(wipe_screen, wipe, false, "approval:2", coordinator, started),
          "critical screen requires local confirmation");
    Check(!presenter.Start(wipe_screen, wipe, true, "approval:2", coordinator, started),
          "UI confirmation and a supplied reference cannot authorize a critical workflow");

    SubmissionInput submission_input;
    WorkflowSubmissionAdapter submission_adapter(presenter, coordinator, submission_input);
    Check(submission_adapter.SubmitActionId("inspect", started),
          "native adapter forwards typed read-only request to coordinator");
    Check(!submission_adapter.SubmitActionId("unknown", started),
          "native adapter rejects unknown action IDs");
    Check(!submission_adapter.SubmitActionId("wipe", started),
          "native adapter denies critical action without local confirmation");
    submission_input.confirmed = true;
    Check(!submission_adapter.SubmitActionId("wipe", started),
          "native adapter still requires independent scoped approval");
    submission_input.approval = "approval:adapter";
    Check(!submission_adapter.SubmitActionId("wipe", started),
          "native adapter remains fail-closed without trusted Core authorization");
    submission_input.build_ok = false;
    Check(!submission_adapter.SubmitActionId("inspect", started),
          "native adapter fails closed when UI input cannot be built");

    submission_input.build_ok = true;
    SubmissionObserver observer;
    CoreWorkflowSubmissionDispatcher submit_dispatcher(
        presenter, submission_adapter, observer);
    Check(submit_dispatcher.Dispatch(
        {"inspect", "inspect", "package.inspect", ActionRisk::kReadOnly}) &&
        observer.calls == 1 &&
        observer.last_screen.kind == WorkflowKind::kInspectPackage,
        "native dashboard submission dispatches completed form through Core coordinator");
    Check(!submit_dispatcher.Dispatch(
        {"wipe", "wipe", "storage.read", ActionRisk::kCritical}) &&
        observer.calls == 1,
        "submission dispatcher rejects capability substitution before submission");
    Check(!submit_dispatcher.Dispatch(
        {"wipe", "wipe", "partition.wipe", ActionRisk::kReadOnly}) &&
        observer.calls == 1,
        "submission dispatcher rejects risk downgrade before submission");

    CoreWorkflowRuntime runtime(coordinator, submission_input, observer);
    DashboardSnapshot runtime_snapshot{"Test device", "test-build", 0,
        {{"package.inspect", true}}};
    QuickAction inspect_action{"inspect", "Inspect", "package.inspect",
        "inspect", ActionRisk::kReadOnly};
    Check(runtime.dashboard().Invoke(runtime_snapshot, inspect_action, false) &&
          observer.calls == 2 &&
          observer.last_screen.kind == WorkflowKind::kInspectPackage,
          "composed dashboard runtime submits native action through Core and observer");
    Check(runtime.action_dispatcher().Dispatch(
        {"inspect", "inspect", "package.inspect", ActionRisk::kReadOnly}) &&
        observer.calls == 3,
        "composed runtime exposes the same Core-backed action dispatcher");

    WorkflowProgress progress{"ui-operation-1", 25, 100, "copying",
                              WorkflowOutcome::kInProgress, "Processing"};
    auto view = presenter.Project(progress);
    Check(view.state == WorkflowUiState::kRunning && view.percent == 25 &&
          view.phase == "copying", "progress projects to accessible screen state");
    progress.outcome = WorkflowOutcome::kRecoveryRequired;
    view = presenter.Project(progress);
    Check(view.state == WorkflowUiState::kRecoveryRequired,
          "recovery-required state is preserved");
    progress.total = 0;
    view = presenter.Project(progress);
    Check(view.percent == -1, "unknown total is not misrepresented as zero percent");
    Check(presenter.Cancel("ui-operation-1", coordinator) &&
          backend.cancelled == "ui-operation-1", "cancel delegates to workflow coordinator");
    std::cout << "All workflow screen presenter tests passed\n";
}
