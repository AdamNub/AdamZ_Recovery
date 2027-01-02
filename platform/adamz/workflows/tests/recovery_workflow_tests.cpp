#include "adamz/workflows/recovery_workflow.h"

#include <cstdlib>
#include <iostream>
#include <set>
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
        const std::set<std::string> partitions{"partition:data", "partition:system",
                                               "partition:cache", "partition:boot_a"};
        const std::set<std::string> artifacts{"storage:pkg-1", "storage:backup-1",
                                              "storage:archive-1", "host:adb-package-1"};
        if (request.target_reference.rfind("partition:", 0) == 0 &&
            partitions.count(request.target_reference) == 0)
            out.blockers.push_back("unknown simulated partition");
        if (request.target_reference.rfind("storage:", 0) == 0 &&
            request.target_reference.rfind("storage:userdata", 0) != 0)
            out.blockers.push_back("unknown simulated file target");
        if (request.source_reference.rfind("storage:", 0) == 0 &&
            artifacts.count(request.source_reference) == 0 &&
            request.source_reference.rfind("storage:userdata/", 0) != 0)
            out.blockers.push_back("unknown simulated source artifact");
        if (!request.destination_reference.empty() &&
            request.destination_reference.rfind("storage:", 0) != 0)
            out.blockers.push_back("invalid simulated destination");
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
    Check(!coordinator.Start(install, true, "approval:1", result),
          "caller confirmation and a supplied reference cannot authorize install");
    Check(backend.submit_calls == 1, "mutating install is blocked before backend submission");

    WorkflowRequest wipe{WorkflowKind::kWipePartition, "partition:data", "", "", ""};
    Check(RiskFor(wipe.kind) == WorkflowRisk::kCritical, "wipe classified critical");
    Check(!coordinator.Start(wipe, false, "approval:2", result),
          "wipe cannot bypass confirmation");
    Check(!coordinator.Start(wipe, true, "approval:2", result),
          "caller confirmation and a supplied reference cannot authorize wipe");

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

    const WorkflowRequest workflows[] = {
        {WorkflowKind::kInspectPackage, "", "storage:pkg-1", "", ""},
        {WorkflowKind::kInstallPackage, "", "storage:pkg-1", "", ""},
        {WorkflowKind::kCreateBackup, "partition:data", "", "storage:backup-2", ""},
        {WorkflowKind::kRestoreBackup, "partition:data", "storage:backup-1", "", ""},
        {WorkflowKind::kWipePartition, "partition:cache", "", "", ""},
        {WorkflowKind::kMountPartition, "partition:system", "", "", ""},
        {WorkflowKind::kUnmountPartition, "partition:system", "", "", ""},
        {WorkflowKind::kBrowseFiles, "storage:userdata", "", "", ""},
        {WorkflowKind::kCopyFile, "", "storage:userdata/file-a", "storage:userdata/file-b", ""},
        {WorkflowKind::kMoveFile, "", "storage:userdata/file-a", "storage:userdata/file-b", ""},
        {WorkflowKind::kDeleteFile, "storage:userdata/file-a", "", "", ""},
        {WorkflowKind::kCreateDirectory, "", "", "storage:userdata/new-folder", ""},
        {WorkflowKind::kInspectArchive, "", "storage:archive-1", "", ""},
        {WorkflowKind::kCreateArchive, "", "storage:userdata/folder", "storage:archive-2", ""},
        {WorkflowKind::kExtractArchive, "", "storage:archive-1", "storage:userdata/extracted", ""},
        {WorkflowKind::kReadRecoveryLogs, "", "", "", ""},
        {WorkflowKind::kAdbSideload, "", "host:adb-package-1", "", ""},
        {WorkflowKind::kStartMtp, "", "", "", ""},
        {WorkflowKind::kStopMtp, "", "", "", ""},
        {WorkflowKind::kReboot, "", "", "", ""}
    };
    int before_all = backend.submit_calls;
    int read_only_workflows = 0;
    for (const auto& request : workflows) {
        const auto risk = RiskFor(request.kind);
        const bool started = coordinator.Start(
            request, true, "approval:simulated", result);
        if (risk == WorkflowRisk::kReadOnly) {
            Check(started, "read-only workflow passes identity and preflight");
            Check(result.risk == risk && result.submission.accepted,
                  "read-only workflow result is returned");
            ++read_only_workflows;
        } else {
            Check(!started, "mutating and critical workflows fail closed without Core authorization");
        }
    }
    Check(backend.submit_calls == before_all + read_only_workflows &&
          read_only_workflows == 4,
          "only the four reviewed read-only workflow types reach the backend");

    WorkflowRequest missing_partition{WorkflowKind::kWipePartition, "partition:unknown", "", "", ""};
    Check(!coordinator.Start(missing_partition, true, "approval:bad-partition", result),
          "unknown simulated partition rejected");
    WorkflowRequest missing_artifact{WorkflowKind::kInstallPackage, "", "storage:missing-package", "", ""};
    Check(!coordinator.Start(missing_artifact, true, "approval:bad-artifact", result),
          "missing simulated package rejected");
    WorkflowRequest missing_destination{WorkflowKind::kCreateArchive, "", "storage:userdata/folder", "", ""};
    Check(!coordinator.Start(missing_destination, true, "approval:missing-destination", result),
          "archive creation requires a destination reference");
    std::cout << "All recovery workflow tests passed\n";
}
