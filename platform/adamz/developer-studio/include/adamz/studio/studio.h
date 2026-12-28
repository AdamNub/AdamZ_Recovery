#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include "adamz/core/types.h"
namespace adamz::studio {
enum class TaskKind { kValidateDeviceTree, kBuildBootImage, kRunTests, kCollectDiagnostics };
enum class JobState { kQueued, kRunning, kSucceeded, kFailed, kCancelled };
struct WorkspaceManifest {
    std::string workspace_id;
    std::string platform;
    std::string source_revision;
    std::uint32_t schema_version{1};
};
struct BuildTask {
    std::string task_id;
    TaskKind kind{TaskKind::kRunTests};
    std::string workspace_id;
    std::string input_reference;
};
struct StudioJob {
    std::string job_id;
    JobState state{JobState::kQueued};
    std::string diagnostic_code;
};
class IWorkspaceCatalog {
public:
    virtual ~IWorkspaceCatalog() = default;
    virtual bool Contains(const std::string& workspace_id) const = 0;
};
class IBuildBackend {
public:
    virtual ~IBuildBackend() = default;
    // Must submit to a separately managed PC/build server. No shell command
    // strings, device block paths, or recovery-side compilation are accepted.
    virtual core::Result<std::string> Submit(const BuildTask& task) = 0;
};
class DeveloperStudio final {
public:
    DeveloperStudio(const IWorkspaceCatalog& workspaces, IBuildBackend& backend)
        : workspaces_(workspaces), backend_(backend) {}
    core::Result<StudioJob> Submit(const WorkspaceManifest& manifest,
                                   const BuildTask& task);
private:
    static bool SafeToken(const std::string& value, std::size_t maximum);
    const IWorkspaceCatalog& workspaces_;
    IBuildBackend& backend_;
};
}  // namespace adamz::studio
