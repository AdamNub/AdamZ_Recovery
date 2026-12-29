#include "adamz/ui/workflow_screens.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace adamz::ui {
using workflows::WorkflowKind;
using workflows::WorkflowRisk;

WorkflowScreenModel WorkflowScreenPresenter::Describe(WorkflowKind kind) const {
    WorkflowScreenModel model;
    model.kind = kind;
    model.risk = workflows::RiskFor(kind);
    model.requires_local_confirmation = model.risk != WorkflowRisk::kReadOnly;
    model.requires_scoped_approval = model.risk != WorkflowRisk::kReadOnly;
    switch (kind) {
        case WorkflowKind::kInspectPackage:
            model.title = "Inspect package";
            model.description = "Review package metadata and verification evidence without installing.";
            model.primary_action = "Inspect package";
            model.fields = {WorkflowField::kPackageArtifact};
            break;
        case WorkflowKind::kInstallPackage:
            model.title = "Install package";
            model.description = "Preflight package, device compatibility and target slot before submission.";
            model.primary_action = "Install";
            model.fields = {WorkflowField::kPackageArtifact};
            model.safety_notes = {"A verified package and fresh device preflight are required.",
                                  "Slotted devices must target the verified inactive slot."};
            break;
        case WorkflowKind::kCreateBackup:
            model.title = "Create backup";
            model.description = "Select logical partitions and a destination for a new backup.";
            model.primary_action = "Create backup";
            model.fields = {WorkflowField::kPartition, WorkflowField::kStorageDestination};
            model.safety_notes = {"Backup destination capacity and partition sizes must be checked."};
            break;
        case WorkflowKind::kRestoreBackup:
            model.title = "Restore backup";
            model.description = "Verify backup integrity and target compatibility before restore.";
            model.primary_action = "Restore";
            model.fields = {WorkflowField::kBackupArtifact, WorkflowField::kPartition};
            model.safety_notes = {"Restore overwrites target data and requires scoped approval."};
            break;
        case WorkflowKind::kWipePartition:
            model.title = "Wipe partition";
            model.description = "Erase a verified logical target after explicit confirmation.";
            model.primary_action = "Wipe";
            model.fields = {WorkflowField::kPartition};
            model.safety_notes = {"Destructive operation. Target identity and size must be revalidated."};
            break;
        case WorkflowKind::kMountPartition:
            model.title = "Mount partition";
            model.description = "Request a mount after filesystem and device preflight.";
            model.primary_action = "Mount";
            model.fields = {WorkflowField::kPartition};
            break;
        case WorkflowKind::kUnmountPartition:
            model.title = "Unmount partition";
            model.description = "Check active users and pending operations before unmount.";
            model.primary_action = "Unmount";
            model.fields = {WorkflowField::kPartition};
            break;
        case WorkflowKind::kBrowseFiles:
            model.title = "Browse files";
            model.description = "Browse a provider-scoped storage reference without exposing block paths.";
            model.primary_action = "Open";
            model.fields = {WorkflowField::kStorageReference};
            break;
        case WorkflowKind::kCopyFile:
            model.title = "Copy file";
            model.description = "Copy between validated provider-scoped file references.";
            model.primary_action = "Copy";
            model.fields = {WorkflowField::kFileSource, WorkflowField::kFileDestination};
            break;
        case WorkflowKind::kMoveFile:
            model.title = "Move file";
            model.description = "Move a file after source and destination preflight.";
            model.primary_action = "Move";
            model.fields = {WorkflowField::kFileSource, WorkflowField::kFileDestination};
            break;
        case WorkflowKind::kDeleteFile:
            model.title = "Delete file";
            model.description = "Delete one validated file reference.";
            model.primary_action = "Delete";
            model.fields = {WorkflowField::kStorageReference};
            model.safety_notes = {"Deletion is not reversible unless a provider explicitly supports recovery."};
            break;
        case WorkflowKind::kCreateDirectory:
            model.title = "Create folder";
            model.description = "Create a directory within a validated storage provider.";
            model.primary_action = "Create folder";
            model.fields = {WorkflowField::kFileDestination};
            break;
        case WorkflowKind::kInspectArchive:
            model.title = "Inspect archive";
            model.description = "Inspect archive metadata and entries without extraction.";
            model.primary_action = "Inspect archive";
            model.fields = {WorkflowField::kArchiveArtifact};
            break;
        case WorkflowKind::kCreateArchive:
            model.title = "Create archive";
            model.description = "Create an archive from a provider-scoped directory reference.";
            model.primary_action = "Create archive";
            model.fields = {WorkflowField::kStorageReference, WorkflowField::kArchiveDestination};
            break;
        case WorkflowKind::kExtractArchive:
            model.title = "Extract archive";
            model.description = "Validate archive entries and extraction destination before writing.";
            model.primary_action = "Extract";
            model.fields = {WorkflowField::kArchiveArtifact, WorkflowField::kArchiveDestination};
            model.safety_notes = {"Archive paths must be checked for traversal and overwrite conflicts."};
            break;
        case WorkflowKind::kReadRecoveryLogs:
            model.title = "Recovery logs";
            model.description = "View bounded, sanitized recovery diagnostics.";
            model.primary_action = "View logs";
            model.fields = {WorkflowField::kLogFilter};
            break;
        case WorkflowKind::kAdbSideload:
            model.title = "ADB sideload";
            model.description = "Receive a package through the approved local sideload transport.";
            model.primary_action = "Start sideload";
            model.fields = {WorkflowField::kHostPackage};
            model.safety_notes = {"The received package must pass the normal install verification pipeline."};
            break;
        case WorkflowKind::kStartMtp:
            model.title = "Enable MTP";
            model.description = "Start the supported MTP service after storage readiness checks.";
            model.primary_action = "Enable MTP";
            break;
        case WorkflowKind::kStopMtp:
            model.title = "Disable MTP";
            model.description = "Stop MTP and release provider handles safely.";
            model.primary_action = "Disable MTP";
            break;
        case WorkflowKind::kReboot:
            model.title = "Reboot";
            model.description = "Verify there are no active operations before selecting a reboot target.";
            model.primary_action = "Reboot";
            model.safety_notes = {"Critical lifecycle operation. Active operations must reach a safe terminal state."};
            break;
    }
    return model;
}

bool WorkflowScreenPresenter::Start(
    const WorkflowScreenModel& screen, const workflows::WorkflowRequest& request,
    bool confirmed, const std::string& approval,
    workflows::RecoveryWorkflowCoordinator& coordinator,
    workflows::WorkflowStartResult& result) const {
    if (screen.title.empty() || screen.primary_action.empty() ||
        screen.kind != request.kind ||
        screen.requires_local_confirmation !=
            (workflows::RiskFor(request.kind) != WorkflowRisk::kReadOnly) ||
        screen.requires_scoped_approval !=
            (workflows::RiskFor(request.kind) != WorkflowRisk::kReadOnly)) return false;
    return coordinator.Start(request, confirmed, approval, result);
}

bool WorkflowScreenPresenter::Cancel(
    const std::string& operation_id,
    workflows::RecoveryWorkflowCoordinator& coordinator) const {
    return coordinator.Cancel(operation_id);
}

namespace {
bool WorkflowKindForAction(const std::string& id, WorkflowKind& kind) {
    static const std::pair<const char*, WorkflowKind> mappings[] = {
        {"inspect", WorkflowKind::kInspectPackage},
        {"install", WorkflowKind::kInstallPackage},
        {"backup", WorkflowKind::kCreateBackup},
        {"restore", WorkflowKind::kRestoreBackup},
        {"wipe", WorkflowKind::kWipePartition},
        {"mount", WorkflowKind::kMountPartition},
        {"unmount", WorkflowKind::kUnmountPartition},
        {"files", WorkflowKind::kBrowseFiles},
        {"copy_file", WorkflowKind::kCopyFile},
        {"move_file", WorkflowKind::kMoveFile},
        {"delete_file", WorkflowKind::kDeleteFile},
        {"create_directory", WorkflowKind::kCreateDirectory},
        {"inspect_archive", WorkflowKind::kInspectArchive},
        {"create_archive", WorkflowKind::kCreateArchive},
        {"extract_archive", WorkflowKind::kExtractArchive},
        {"logs", WorkflowKind::kReadRecoveryLogs},
        {"sideload", WorkflowKind::kAdbSideload},
        {"mtp_start", WorkflowKind::kStartMtp},
        {"mtp_stop", WorkflowKind::kStopMtp},
        {"reboot", WorkflowKind::kReboot},
    };
    const auto found = std::find_if(std::begin(mappings), std::end(mappings),
        [&id](const auto& item) { return id == item.first; });
    if (found == std::end(mappings)) return false;
    kind = found->second;
    return true;
}
}  // namespace

WorkflowSubmissionAdapter::WorkflowSubmissionAdapter(
    WorkflowScreenPresenter& presenter,
    workflows::RecoveryWorkflowCoordinator& coordinator,
    IWorkflowSubmissionInput& input)
    : presenter_(presenter), coordinator_(coordinator), input_(input) {}

bool WorkflowSubmissionAdapter::SubmitActionId(
    const std::string& action_id, workflows::WorkflowStartResult& result) {
    WorkflowKind kind;
    if (!WorkflowKindForAction(action_id, kind)) return false;
    workflows::WorkflowRequest request;
    if (!input_.BuildRequest(kind, request) || request.kind != kind) return false;
    const auto screen = presenter_.Describe(kind);
    const bool confirmed = screen.requires_local_confirmation &&
        input_.LocalConfirmationGranted(kind);
    const std::string approval = screen.requires_scoped_approval
        ? input_.ScopedApprovalReference(kind) : std::string{};
    return presenter_.Start(screen, request, confirmed, approval,
                            coordinator_, result);
}

CoreWorkflowSubmissionDispatcher::CoreWorkflowSubmissionDispatcher(
    WorkflowScreenPresenter& presenter, WorkflowSubmissionAdapter& submission,
    IWorkflowSubmissionObserver& observer)
    : presenter_(presenter), submission_(submission), observer_(observer) {}

bool CoreWorkflowSubmissionDispatcher::Dispatch(const UiActionRequest& request) {
    struct Mapping {
        const char* id;
        const char* capability;
        const char* operation;
        WorkflowKind kind;
    };
    static constexpr Mapping mappings[] = {
        {"inspect","package.inspect","inspect",WorkflowKind::kInspectPackage},
        {"install","package.install","install",WorkflowKind::kInstallPackage},
        {"backup","backup.create","backup",WorkflowKind::kCreateBackup},
        {"restore","backup.restore","restore",WorkflowKind::kRestoreBackup},
        {"wipe","partition.wipe","wipe",WorkflowKind::kWipePartition},
        {"mount","filesystem.mount","mount",WorkflowKind::kMountPartition},
        {"unmount","filesystem.mount","unmount",WorkflowKind::kUnmountPartition},
        {"files","storage.read","files",WorkflowKind::kBrowseFiles},
        {"copy_file","storage.write","copy_file",WorkflowKind::kCopyFile},
        {"move_file","storage.write","move_file",WorkflowKind::kMoveFile},
        {"delete_file","storage.write","delete_file",WorkflowKind::kDeleteFile},
        {"create_directory","storage.write","create_directory",WorkflowKind::kCreateDirectory},
        {"inspect_archive","storage.read","inspect_archive",WorkflowKind::kInspectArchive},
        {"create_archive","archive.write","create_archive",WorkflowKind::kCreateArchive},
        {"extract_archive","archive.write","extract_archive",WorkflowKind::kExtractArchive},
        {"logs","logs.read","logs",WorkflowKind::kReadRecoveryLogs},
        {"sideload","adb.sideload","sideload",WorkflowKind::kAdbSideload},
        {"mtp_start","mtp.control","mtp_start",WorkflowKind::kStartMtp},
        {"mtp_stop","mtp.control","mtp_stop",WorkflowKind::kStopMtp},
        {"reboot","device.reboot","reboot",WorkflowKind::kReboot},
    };
    const auto it = std::find_if(std::begin(mappings), std::end(mappings),
        [&request](const Mapping& mapping) { return request.action_id == mapping.id; });
    if (it == std::end(mappings) || request.required_capability != it->capability ||
        request.operation_type != it->operation) return false;
    const auto screen = presenter_.Describe(it->kind);
    const auto expected_risk = screen.risk == WorkflowRisk::kReadOnly ? ActionRisk::kReadOnly :
        (screen.risk == WorkflowRisk::kCritical ? ActionRisk::kCritical : ActionRisk::kMutating);
    if (request.risk != expected_risk) return false;
    workflows::WorkflowStartResult result;
    if (!submission_.SubmitActionId(request.action_id, result)) return false;
    observer_.OnSubmitted(screen, result);
    return true;
}

CoreWorkflowRuntime::CoreWorkflowRuntime(
    workflows::RecoveryWorkflowCoordinator& coordinator,
    IWorkflowSubmissionInput& input,
    IWorkflowSubmissionObserver& observer)
    : submission_(presenter_, coordinator, input),
      dispatcher_(presenter_, submission_, observer),
      dashboard_(dispatcher_) {}

CoreWorkflowActionDispatcher::CoreWorkflowActionDispatcher(
    WorkflowScreenPresenter& presenter, IWorkflowScreenNavigator& navigator)
    : presenter_(presenter), navigator_(navigator) {}

bool CoreWorkflowActionDispatcher::Dispatch(const UiActionRequest& request) {
    struct Mapping {
        const char* id;
        const char* capability;
        const char* operation;
        WorkflowKind kind;
    };
    static constexpr Mapping mappings[] = {
        {"inspect", "package.inspect", "inspect", WorkflowKind::kInspectPackage},
        {"install", "package.install", "install", WorkflowKind::kInstallPackage},
        {"backup", "backup.create", "backup", WorkflowKind::kCreateBackup},
        {"restore", "backup.restore", "restore", WorkflowKind::kRestoreBackup},
        {"wipe", "partition.wipe", "wipe", WorkflowKind::kWipePartition},
        {"mount", "filesystem.mount", "mount", WorkflowKind::kMountPartition},
        {"unmount", "filesystem.mount", "unmount", WorkflowKind::kUnmountPartition},
        {"files", "storage.read", "files", WorkflowKind::kBrowseFiles},
        {"copy_file", "storage.write", "copy_file", WorkflowKind::kCopyFile},
        {"move_file", "storage.write", "move_file", WorkflowKind::kMoveFile},
        {"delete_file", "storage.write", "delete_file", WorkflowKind::kDeleteFile},
        {"create_directory", "storage.write", "create_directory", WorkflowKind::kCreateDirectory},
        {"inspect_archive", "storage.read", "inspect_archive", WorkflowKind::kInspectArchive},
        {"create_archive", "archive.write", "create_archive", WorkflowKind::kCreateArchive},
        {"extract_archive", "archive.write", "extract_archive", WorkflowKind::kExtractArchive},
        {"logs", "logs.read", "logs", WorkflowKind::kReadRecoveryLogs},
        {"sideload", "adb.sideload", "sideload", WorkflowKind::kAdbSideload},
        {"mtp_start", "mtp.control", "mtp_start", WorkflowKind::kStartMtp},
        {"mtp_stop", "mtp.control", "mtp_stop", WorkflowKind::kStopMtp},
        {"reboot", "device.reboot", "reboot", WorkflowKind::kReboot},
    };
    const auto it = std::find_if(std::begin(mappings), std::end(mappings),
        [&request](const Mapping& mapping) { return request.action_id == mapping.id; });
    if (it == std::end(mappings) || request.required_capability != it->capability ||
        request.operation_type != it->operation) return false;
    const auto screen = presenter_.Describe(it->kind);
    const auto expected_risk = screen.risk == WorkflowRisk::kReadOnly ? ActionRisk::kReadOnly :
        (screen.risk == WorkflowRisk::kCritical ? ActionRisk::kCritical : ActionRisk::kMutating);
    if (request.risk != expected_risk) return false;
    return navigator_.Open(screen);
}

bool CoreWorkflowActionDispatcher::DispatchActionId(const std::string& id) {
    struct Mapping {
        const char* id;
        const char* capability;
        const char* operation;
        WorkflowKind kind;
    };
    static constexpr Mapping mappings[] = {
        {"inspect","package.inspect","inspect",WorkflowKind::kInspectPackage},
        {"install","package.install","install",WorkflowKind::kInstallPackage},
        {"backup","backup.create","backup",WorkflowKind::kCreateBackup},
        {"restore","backup.restore","restore",WorkflowKind::kRestoreBackup},
        {"wipe","partition.wipe","wipe",WorkflowKind::kWipePartition},
        {"mount","filesystem.mount","mount",WorkflowKind::kMountPartition},
        {"unmount","filesystem.mount","unmount",WorkflowKind::kUnmountPartition},
        {"files","storage.read","files",WorkflowKind::kBrowseFiles},
        {"copy_file","storage.write","copy_file",WorkflowKind::kCopyFile},
        {"move_file","storage.write","move_file",WorkflowKind::kMoveFile},
        {"delete_file","storage.write","delete_file",WorkflowKind::kDeleteFile},
        {"create_directory","storage.write","create_directory",WorkflowKind::kCreateDirectory},
        {"inspect_archive","storage.read","inspect_archive",WorkflowKind::kInspectArchive},
        {"create_archive","archive.write","create_archive",WorkflowKind::kCreateArchive},
        {"extract_archive","archive.write","extract_archive",WorkflowKind::kExtractArchive},
        {"logs","logs.read","logs",WorkflowKind::kReadRecoveryLogs},
        {"sideload","adb.sideload","sideload",WorkflowKind::kAdbSideload},
        {"mtp_start","mtp.control","mtp_start",WorkflowKind::kStartMtp},
        {"mtp_stop","mtp.control","mtp_stop",WorkflowKind::kStopMtp},
        {"reboot","device.reboot","reboot",WorkflowKind::kReboot},
    };
    const auto it = std::find_if(std::begin(mappings), std::end(mappings),
        [&id](const Mapping& mapping) { return id == mapping.id; });
    if (it == std::end(mappings)) return false;
    const auto screen = presenter_.Describe(it->kind);
    const auto risk = screen.risk == WorkflowRisk::kReadOnly ? ActionRisk::kReadOnly :
        (screen.risk == WorkflowRisk::kCritical ? ActionRisk::kCritical : ActionRisk::kMutating);
    return Dispatch({it->id, it->operation, it->capability, risk});
}

WorkflowProgressView WorkflowScreenPresenter::Project(
    const workflows::WorkflowProgress& progress) const {
    WorkflowProgressView view;
    view.operation_id = progress.operation_id;
    view.phase = progress.phase;
    view.safe_detail = progress.safe_detail;
    if (progress.total > 0 && progress.completed <= progress.total) {
        view.percent = static_cast<int>((static_cast<long double>(progress.completed) /
                                      static_cast<long double>(progress.total)) * 100.0L);
    }
    switch (progress.outcome) {
        case workflows::WorkflowOutcome::kInProgress: view.state = WorkflowUiState::kRunning; break;
        case workflows::WorkflowOutcome::kSucceeded: view.state = WorkflowUiState::kSucceeded; break;
        case workflows::WorkflowOutcome::kFailed: view.state = WorkflowUiState::kFailed; break;
        case workflows::WorkflowOutcome::kCancelled: view.state = WorkflowUiState::kCancelled; break;
        case workflows::WorkflowOutcome::kPartial: view.state = WorkflowUiState::kPartial; break;
        case workflows::WorkflowOutcome::kRecoveryRequired: view.state = WorkflowUiState::kRecoveryRequired; break;
    }
    return view;
}

}  // namespace adamz::ui
