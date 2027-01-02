#include "adamz/workflows/recovery_workflow.h"

#include <algorithm>
#include <utility>

namespace adamz::workflows {
namespace {
bool SafeReference(const std::string& value, bool optional) {
    if (value.empty()) return optional;
    if (value.size() > 192 || value.front() == '/' || value.find('\\') != std::string::npos ||
        value.find("//") != std::string::npos) return false;
    for (char c : value) {
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' ||
            c == ':' || c == '/';
        if (!allowed) return false;
    }
    std::size_t start = 0;
    while (start <= value.size()) {
        const auto end = value.find('/', start);
        const auto segment = value.substr(start, end == std::string::npos ?
                                           std::string::npos : end - start);
        if (segment == "." || segment == "..") return false;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return true;
}

bool ValidRequest(const WorkflowRequest& request) {
    const auto kind = static_cast<unsigned>(request.kind);
    if (kind > static_cast<unsigned>(WorkflowKind::kReboot)) return false;
    if (!SafeReference(request.target_reference, true) ||
        !SafeReference(request.source_reference, true) ||
        !SafeReference(request.destination_reference, true) ||
        !SafeReference(request.options_reference, true)) return false;
    switch (request.kind) {
        case WorkflowKind::kInspectPackage:
        case WorkflowKind::kInstallPackage:
        case WorkflowKind::kInspectArchive:
        case WorkflowKind::kAdbSideload:
            return !request.source_reference.empty();
        case WorkflowKind::kCreateArchive:
        case WorkflowKind::kExtractArchive:
            return !request.source_reference.empty() && !request.destination_reference.empty();
        case WorkflowKind::kCreateBackup:
            return !request.target_reference.empty() && !request.destination_reference.empty();
        case WorkflowKind::kRestoreBackup:
            return !request.target_reference.empty() && !request.source_reference.empty();
        case WorkflowKind::kWipePartition:
        case WorkflowKind::kMountPartition:
        case WorkflowKind::kUnmountPartition:
            return !request.target_reference.empty();
        case WorkflowKind::kCopyFile:
        case WorkflowKind::kMoveFile:
            return !request.source_reference.empty() && !request.destination_reference.empty();
        case WorkflowKind::kDeleteFile:
            return !request.target_reference.empty();
        case WorkflowKind::kCreateDirectory:
            return !request.destination_reference.empty();
        case WorkflowKind::kBrowseFiles:
        case WorkflowKind::kReadRecoveryLogs:
        case WorkflowKind::kStartMtp:
        case WorkflowKind::kStopMtp:
        case WorkflowKind::kReboot:
            return true;
    }
    return false;
}
bool ValidOperationId(const std::string& id) {
    return !id.empty() && id.size() <= 96 && SafeReference(id, false);
}
}  // namespace

WorkflowRisk RiskFor(WorkflowKind kind) noexcept {
    switch (kind) {
        case WorkflowKind::kInspectPackage:
        case WorkflowKind::kBrowseFiles:
        case WorkflowKind::kInspectArchive:
        case WorkflowKind::kReadRecoveryLogs:
            return WorkflowRisk::kReadOnly;
        case WorkflowKind::kWipePartition:
        case WorkflowKind::kReboot:
            return WorkflowRisk::kCritical;
        default:
            return WorkflowRisk::kMutating;
    }
}

RecoveryWorkflowCoordinator::RecoveryWorkflowCoordinator(IRecoveryWorkflowBackend& backend)
    : backend_(backend) {}

bool RecoveryWorkflowCoordinator::Start(const WorkflowRequest& request,
                                        bool confirmed,
                                        const std::string& approval_reference,
                                        WorkflowStartResult& result) {
    if (!ValidRequest(request)) return false;
    const WorkflowRisk risk = RiskFor(request.kind);
    // This facade does not own a trusted approval registry and a UI boolean
    // plus caller-supplied reference is not authorization. Until the workflow
    // backend is wired to the Core AuthorizationRegistry, dispatch read-only
    // workflows only; all mutating/critical workflows fail closed.
    if (risk != WorkflowRisk::kReadOnly) return false;
    (void)confirmed;
    (void)approval_reference;

    VerifiedDeviceContext context;
    if (!backend_.QueryVerifiedDeviceContext(context) ||
        !context.identity_verified || context.hardware_id.empty() ||
        context.hardware_id.size() > 128 || context.catalog_generation == 0) return false;

    WorkflowPreflight preflight;
    if (!backend_.Preflight(request, context, preflight)) return false;
    if (!preflight.ready || preflight.hardware_id != context.hardware_id ||
        preflight.catalog_generation != context.catalog_generation ||
        preflight.evidence_reference.empty() || preflight.evidence_reference.size() > 192 ||
        !SafeReference(preflight.evidence_reference, false) ||
        !preflight.blockers.empty()) return false;

    WorkflowSubmission submission;
    if (!backend_.Submit(request, preflight, approval_reference, submission) ||
        !submission.accepted || !ValidOperationId(submission.operation_id)) return false;

    result = {risk, std::move(preflight), std::move(submission)};
    return true;
}

bool RecoveryWorkflowCoordinator::Query(const std::string& id, WorkflowProgress& progress) {
    if (!ValidOperationId(id)) return false;
    WorkflowProgress candidate;
    if (!backend_.QueryProgress(id, candidate) || candidate.operation_id != id ||
        candidate.phase.size() > 64 || candidate.safe_detail.size() > 256 ||
        (candidate.completed > candidate.total && candidate.total != 0)) return false;
    const auto outcome = static_cast<unsigned>(candidate.outcome);
    if (outcome > static_cast<unsigned>(WorkflowOutcome::kRecoveryRequired)) return false;
    progress = std::move(candidate);
    return true;
}

bool RecoveryWorkflowCoordinator::Cancel(const std::string& id) {
    return ValidOperationId(id) && backend_.RequestCancellation(id);
}

}  // namespace adamz::workflows
