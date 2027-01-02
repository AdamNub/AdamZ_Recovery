#pragma once

#include <string>
#include <vector>

#include "adamz/workflows/recovery_workflow.h"
#include "adamz/ui/dashboard.h"

namespace adamz::ui {

enum class WorkflowField {
    kPackageArtifact, kPartition, kBackupArtifact, kStorageDestination,
    kStorageReference, kFileSource, kFileDestination, kArchiveArtifact,
    kArchiveDestination, kLogFilter, kHostPackage
};

enum class WorkflowUiState {
    kIdle, kPreflight, kAwaitingApproval, kRunning, kSucceeded,
    kFailed, kCancelled, kPartial, kRecoveryRequired
};

struct WorkflowScreenModel {
    workflows::WorkflowKind kind{workflows::WorkflowKind::kInspectPackage};
    std::string title;
    std::string description;
    std::string primary_action;
    workflows::WorkflowRisk risk{workflows::WorkflowRisk::kReadOnly};
    std::vector<WorkflowField> fields;
    std::vector<std::string> safety_notes;
    bool requires_local_confirmation{false};
    bool requires_scoped_approval{false};
};

struct WorkflowProgressView {
    WorkflowUiState state{WorkflowUiState::kIdle};
    std::string operation_id;
    std::string phase;
    std::string safe_detail;
    int percent{-1};  // -1 means the backend has not supplied a total.
};

class IWorkflowScreenNavigator {
public:
    virtual ~IWorkflowScreenNavigator() = default;
    virtual bool Open(const WorkflowScreenModel& screen) = 0;
};

class WorkflowScreenPresenter {
public:
    WorkflowScreenModel Describe(workflows::WorkflowKind kind) const;
    bool Start(const WorkflowScreenModel& screen,
               const workflows::WorkflowRequest& request,
               bool user_confirmed, const std::string& approval_reference,
               workflows::RecoveryWorkflowCoordinator& coordinator,
               workflows::WorkflowStartResult& result) const;
    bool Cancel(const std::string& operation_id,
                workflows::RecoveryWorkflowCoordinator& coordinator) const;
    WorkflowProgressView Project(const workflows::WorkflowProgress& progress) const;
};

// Supplies opaque logical references collected by the native UI.
class IWorkflowSubmissionInput {
public:
    virtual ~IWorkflowSubmissionInput() = default;
    virtual bool BuildRequest(workflows::WorkflowKind kind,
                              workflows::WorkflowRequest& request) = 0;
    virtual bool LocalConfirmationGranted(workflows::WorkflowKind kind) = 0;
    virtual std::string ScopedApprovalReference(workflows::WorkflowKind kind) = 0;
};

// Native submission boundary. Requests pass through the Core workflow
// coordinator. Mutating/critical workflows remain blocked until a trusted
// Core approval adapter is integrated; UI booleans/references are not authority.
class WorkflowSubmissionAdapter {
public:
    WorkflowSubmissionAdapter(WorkflowScreenPresenter& presenter,
                              workflows::RecoveryWorkflowCoordinator& coordinator,
                              IWorkflowSubmissionInput& input);
    bool SubmitActionId(const std::string& action_id,
                        workflows::WorkflowStartResult& result);
private:
    WorkflowScreenPresenter& presenter_;
    workflows::RecoveryWorkflowCoordinator& coordinator_;
    IWorkflowSubmissionInput& input_;
};

// Receives the result after a native form has collected its fields. The observer
// updates the screen/progress model; it must not perform device I/O.
class IWorkflowSubmissionObserver {
public:
    virtual ~IWorkflowSubmissionObserver() = default;
    virtual void OnSubmitted(const WorkflowScreenModel& screen,
                             const workflows::WorkflowStartResult& result) = 0;
};

// Dispatches a completed native form through the typed workflow adapter. This
// is the submission half of the dashboard flow; navigation remains separate.
class CoreWorkflowSubmissionDispatcher final : public IUiActionDispatcher {
public:
    CoreWorkflowSubmissionDispatcher(WorkflowScreenPresenter& presenter,
                                     WorkflowSubmissionAdapter& submission,
                                     IWorkflowSubmissionObserver& observer);
    bool Dispatch(const UiActionRequest& request) override;
private:
    WorkflowScreenPresenter& presenter_;
    WorkflowSubmissionAdapter& submission_;
    IWorkflowSubmissionObserver& observer_;
};

// Owns the native dashboard submission path while keeping all device I/O,
 // approval and execution behind the injected Core workflow coordinator.
class CoreWorkflowRuntime final {
public:
    CoreWorkflowRuntime(workflows::RecoveryWorkflowCoordinator& coordinator,
                        IWorkflowSubmissionInput& input,
                        IWorkflowSubmissionObserver& observer);
    DashboardPresenter& dashboard() { return dashboard_; }
    IUiActionDispatcher& action_dispatcher() { return dispatcher_; }
    WorkflowScreenPresenter& presenter() { return presenter_; }
    WorkflowSubmissionAdapter& submission_adapter() { return submission_; }

private:
    WorkflowScreenPresenter presenter_;
    WorkflowSubmissionAdapter submission_;
    CoreWorkflowSubmissionDispatcher dispatcher_;
    DashboardPresenter dashboard_;
};

class CoreWorkflowActionDispatcher final : public IUiActionDispatcher {
public:
    CoreWorkflowActionDispatcher(WorkflowScreenPresenter& presenter,
                                 IWorkflowScreenNavigator& navigator);
    bool Dispatch(const UiActionRequest& request) override;
    bool DispatchActionId(const std::string& action_id);
private:
    WorkflowScreenPresenter& presenter_;
    IWorkflowScreenNavigator& navigator_;
};

}  // namespace adamz::ui
