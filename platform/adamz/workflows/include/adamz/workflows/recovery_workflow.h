#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace adamz::workflows {

enum class WorkflowKind {
    kInspectPackage, kInstallPackage, kCreateBackup, kRestoreBackup,
    kWipePartition, kMountPartition, kUnmountPartition, kBrowseFiles,
    kCopyFile, kMoveFile, kDeleteFile, kCreateDirectory,
    kInspectArchive, kCreateArchive, kExtractArchive,
    kReadRecoveryLogs, kAdbSideload, kStartMtp, kStopMtp, kReboot
};

enum class WorkflowRisk { kReadOnly, kMutating, kCritical };
enum class WorkflowOutcome {
    kInProgress, kSucceeded, kFailed, kCancelled, kPartial, kRecoveryRequired
};

struct WorkflowRequest {
    WorkflowKind kind{WorkflowKind::kInspectPackage};
    // Opaque logical references only. Raw block paths and shell commands are forbidden.
    std::string target_reference;
    std::string source_reference;
    std::string destination_reference;
    std::string options_reference;
};

struct VerifiedDeviceContext {
    bool identity_verified{false};
    std::string hardware_id;
    std::uint64_t catalog_generation{0};
};

struct WorkflowPreflight {
    bool ready{false};
    std::string hardware_id;
    std::uint64_t catalog_generation{0};
    std::string evidence_reference;
    std::vector<std::string> blockers;
    std::vector<std::string> warnings;
};

struct WorkflowSubmission {
    bool accepted{false};
    std::string operation_id;
};

struct WorkflowProgress {
    std::string operation_id;
    std::uint64_t completed{0};
    std::uint64_t total{0};
    std::string phase;
    WorkflowOutcome outcome{WorkflowOutcome::kInProgress};
    std::string safe_detail;
};

struct WorkflowStartResult {
    WorkflowRisk risk{WorkflowRisk::kReadOnly};
    WorkflowPreflight preflight;
    WorkflowSubmission submission;
};

class IRecoveryWorkflowBackend {
public:
    virtual ~IRecoveryWorkflowBackend() = default;
    virtual bool QueryVerifiedDeviceContext(VerifiedDeviceContext& context) = 0;
    virtual bool Preflight(const WorkflowRequest& request,
                           const VerifiedDeviceContext& context,
                           WorkflowPreflight& result) = 0;
    // The backend must submit through Core/Recovery Bridge. It must not accept
    // UI confirmation as authorization; approval_reference is independently
    // validated by the trusted Core security path.
    virtual bool Submit(const WorkflowRequest& request,
                        const WorkflowPreflight& preflight,
                        const std::string& approval_reference,
                        WorkflowSubmission& result) = 0;
    virtual bool QueryProgress(const std::string& operation_id,
                               WorkflowProgress& progress) = 0;
    virtual bool RequestCancellation(const std::string& operation_id) = 0;
};

WorkflowRisk RiskFor(WorkflowKind kind) noexcept;

class RecoveryWorkflowCoordinator {
public:
    explicit RecoveryWorkflowCoordinator(IRecoveryWorkflowBackend& backend);
    bool Start(const WorkflowRequest& request, bool user_confirmed,
               const std::string& approval_reference, WorkflowStartResult& result);
    bool Query(const std::string& operation_id, WorkflowProgress& progress);
    bool Cancel(const std::string& operation_id);
private:
    IRecoveryWorkflowBackend& backend_;
};

}  // namespace adamz::workflows
