#include "adamz/workflows/recovery_workflow.h"

#include <cstdlib>
#include <iostream>
#include <string>

using namespace adamz::workflows;
namespace {
void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
class FakeBackend final : public IRecoveryWorkflowBackend {
public:
    bool QueryVerifiedDeviceContext(VerifiedDeviceContext& out) override {
        ++identity_queries;
        if (!identity_ok) return false;
        out = context;
        return true;
    }
    bool Preflight(const WorkflowRequest& request, const VerifiedDeviceContext& ctx,
                  WorkflowPreflight& out) override {
        ++preflight_calls;
        last_request = request;
        if (!preflight_call_ok) return false;
        out = preflight;
        if (change_generation) out.catalog_generation++;
        if (change_hardware) out.hardware_id = "different-device";
        return ctx.identity_verified;
    }
    bool Submit(const WorkflowRequest&, const WorkflowPreflight&,
                const std::string& approval, WorkflowSubmission& out) override {
        ++submit_calls;
        last_approval = approval;
        if (!submit_ok) return false;
        out = {true, "operation-42"};
        return true;
    }
    bool QueryProgress(const std::string& id, WorkflowProgress& out) override {
        if (!progress_ok) return false;
        out = {id, 5, 10, "processing", WorkflowOutcome::kInProgress, "Working"};
        return true;
    }
    bool RequestCancellation(const std::string& id) override {
        last_cancelled = id;
        return cancel_ok;
    }
    VerifiedDeviceContext context{true, "verified-hardware", 17};
    WorkflowPreflight preflight{true, "verified-hardware", 17, "evidence:17", {}, {}};
    WorkflowRequest last_request{};
    std::string last_approval, last_cancelled;
    bool identity_ok{true}, preflight_call_ok{true}, submit_ok{true};
    bool change_generation{false}, change_hardware{false}, progress_ok{true}, cancel_ok{true};
    int identity_queries{0}, preflight_calls{0}, submit_calls{0};
};
}
int main() {
    FakeBackend backend;
    RecoveryWorkflowCoordinator coordinator(backend);
    WorkflowStartResult result;

    WorkflowRequest inspect{WorkflowKind::kInspectPackage, "", "storage:pkg-1", "", ""};
    Check(coordinator.Start(inspect, false, "", result), "read-only package inspection starts");
    Check(result.risk == WorkflowRisk::kReadOnly && backend.submit_calls == 1,
          "read-only inspection needs no destructive approval");

    WorkflowRequest install{WorkflowKind::kInstallPackage, "", "storage:pkg-1", "", ""};
    Check(!coordinator.Start(install, true, "", result), "install requires trusted approval reference");
    Check(backend.submit_calls == 1, "missing approval denied before submit");
    Check(!coordinator.Start(install, false, "approval:1", result),
          "install requires explicit UI confirmation");
    Check(coordinator.Start(install, true, "approval:1", result),
          "install submits after confirmation and approval reference");
    Check(backend.last_approval == "approval:1", "approval reference reaches trusted backend");

    WorkflowRequest wipe{WorkflowKind::kWipePartition, "partition:data", "", "", ""};
    Check(RiskFor(wipe.kind) == WorkflowRisk::kCritical, "wipe classified critical");
    Check(!coordinator.Start(wipe, false, "approval:2", result),
          "wipe cannot bypass confirmation");
    Check(coordinator.Start(wipe, true, "approval:2", result), "approved wipe passes preflight");

    WorkflowRequest bad = install;
    bad.source_reference = "../escape.zip";
    Check(!coordinator.Start(bad, true, "approval:3", result),
          "path traversal artifact reference rejected");
    bad = install;
    bad.source_reference = "/dev/block/by-name/boot";
    Check(!coordinator.Start(bad, true, "approval:3", result),
          "raw block path rejected at UI workflow boundary");

    backend.change_generation = true;
    Check(!coordinator.Start(install, true, "approval:4", result),
          "stale partition catalog generation denied");
    backend.change_generation = false;
    backend.change_hardware = true;
    Check(!coordinator.Start(install, true, "approval:5", result),
          "hardware identity mismatch denied");
    backend.change_hardware = false;
    backend.preflight.blockers = {"target is not writable"};
    Check(!coordinator.Start(install, true, "approval:6", result),
          "preflight blockers deny workflow");
    backend.preflight.blockers.clear();
    backend.identity_ok = false;
    Check(!coordinator.Start(install, true, "approval:7", result),
          "unverified device identity denies workflow");
    backend.identity_ok = true;

    WorkflowProgress progress;
    Check(coordinator.Query("operation-42", progress) && progress.completed == 5,
          "operation progress is returned");
    Check(!coordinator.Query("../invalid", progress), "unsafe operation id rejected");
    Check(coordinator.Cancel("operation-42") && backend.last_cancelled == "operation-42",
          "cancellation is routed to backend");
    Check(!coordinator.Cancel("../invalid"), "unsafe cancellation id rejected");

    const WorkflowKind kinds[] = {
        WorkflowKind::kCreateBackup, WorkflowKind::kRestoreBackup,
        WorkflowKind::kMountPartition, WorkflowKind::kUnmountPartition,
        WorkflowKind::kBrowseFiles, WorkflowKind::kCopyFile,
        WorkflowKind::kMoveFile, WorkflowKind::kDeleteFile,
        WorkflowKind::kCreateDirectory, WorkflowKind::kInspectArchive,
        WorkflowKind::kCreateArchive, WorkflowKind::kExtractArchive,
        WorkflowKind::kReadRecoveryLogs, WorkflowKind::kAdbSideload,
        WorkflowKind::kStartMtp, WorkflowKind::kStopMtp, WorkflowKind::kReboot
    };
    for (const auto kind : kinds) {
        const auto risk = RiskFor(kind);
        Check(risk == WorkflowRisk::kReadOnly || risk == WorkflowRisk::kMutating ||
              risk == WorkflowRisk::kCritical, "every workflow has a risk classification");
    }
    std::cout << "All recovery workflow tests passed\n";
}
