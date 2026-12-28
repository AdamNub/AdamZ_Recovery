#pragma once

#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "adamz/core/types.h"
#include "adamz/plugins/plugin_manifest.h"

namespace adamz::plugins {

enum class PluginState { kDiscovered, kValidated, kAwaitingApproval, kReady, kRunning, kStopped, kRevoked, kFailed };

struct PluginSignatureEvidence {
    bool verified{false};
    std::string publisher_id;
    std::string package_digest;
    std::string trust_reference;
};

class IPluginSignatureVerifier {
public:
    virtual ~IPluginSignatureVerifier() = default;
    virtual PluginSignatureEvidence Verify(const std::string& opaque_package_reference) = 0;
};

class IPluginPermissionConsent {
public:
    virtual ~IPluginPermissionConsent() = default;
    virtual bool Approve(const std::string& plugin_id,
                         const std::vector<std::string>& capabilities) = 0;
};

class IPluginSandboxHost {
public:
    virtual ~IPluginSandboxHost() = default;
    // The host must enforce process/runtime isolation, resource limits and a
    // capability-only RPC boundary. This interface does not implement them.
    virtual bool Start(const std::string& plugin_id,
                       const std::string& opaque_package_reference,
                       const std::vector<std::string>& granted_capabilities) = 0;
    virtual bool Stop(const std::string& plugin_id) = 0;
};

struct PluginSnapshot {
    std::string plugin_id;
    PluginState state{PluginState::kDiscovered};
    std::vector<std::string> granted_capabilities;
    std::string diagnostic_code;
};

class PluginRuntime final {
public:
    PluginRuntime(IPluginSignatureVerifier& verifier,
                  IPluginPermissionConsent& consent,
                  IPluginSandboxHost& sandbox,
                  std::string core_api_version);

    core::Result<PluginSnapshot> Install(const PluginManifest& manifest,
                                         const std::string& opaque_package_reference);
    core::Result<PluginSnapshot> Start(const std::string& plugin_id);
    core::Result<PluginSnapshot> Stop(const std::string& plugin_id);
    core::Result<PluginSnapshot> Revoke(const std::string& plugin_id);
    core::Result<PluginSnapshot> Inspect(const std::string& plugin_id) const;

private:
    struct Entry {
        PluginManifest manifest;
        std::string package_reference;
        PluginSnapshot snapshot;
    };
    static bool SafeId(const std::string& value, std::size_t maximum);
    static bool ValidVersion(const std::string& value);
    static bool Compatible(const std::string& minimum, const std::string& current);
    static bool AllowedCapability(const std::string& capability);
    core::Result<Entry*> FindLocked(const std::string& plugin_id);
    core::Result<const Entry*> FindLocked(const std::string& plugin_id) const;

    IPluginSignatureVerifier& verifier_;
    IPluginPermissionConsent& consent_;
    IPluginSandboxHost& sandbox_;
    std::string core_api_version_;
    mutable std::mutex mutex_;
    std::map<std::string, Entry> entries_;
};

}  // namespace adamz::plugins
