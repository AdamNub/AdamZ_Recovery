#pragma once

#include <string>
#include <vector>

#include "adamz/workflows/recovery_workflow.h"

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

}  // namespace adamz::ui
