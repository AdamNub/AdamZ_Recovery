#pragma once

#include <string>
#include <vector>

namespace adamz::plugins {

struct PluginManifest {
    std::string plugin_id;
    std::string version;
    std::string minimum_core_api;
    std::string publisher_id;
    std::string package_digest;
    std::vector<std::string> requested_capabilities;
};

struct PluginValidation {
    bool structurally_valid{false};
    bool signature_verified{false};
    bool compatible{false};
    std::vector<std::string> errors;
};

class IPluginBroker {
public:
    virtual ~IPluginBroker() = default;
    virtual PluginValidation Validate(const PluginManifest& manifest) = 0;
    virtual bool Grant(const std::string& plugin_id,
                       const std::vector<std::string>& capabilities) = 0;
    virtual bool Revoke(const std::string& plugin_id,
                        const std::vector<std::string>& capabilities) = 0;
};

// Manifest parsing, signature verification and execution isolation are not
// implemented by this contract. Never execute an unverified plugin package.
}  // namespace adamz::plugins
