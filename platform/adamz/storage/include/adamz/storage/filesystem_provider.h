#pragma once

#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "adamz/core/types.h"
#include "adamz/storage/mount_monitor.h"

namespace adamz::storage {

enum class FilesystemOperation {
    kList,
    kReadMetadata,
    kReadFile,
    kWriteFile,
    kFormat,
};

struct FilesystemProviderDescriptor {
    std::string provider_id;
    std::string filesystem_type;
    std::string display_name;
    bool supports_list{false};
    bool supports_metadata{false};
    bool supports_read{false};
    bool supports_write{false};
    bool supports_format{false};
    bool requires_mounted_volume{true};
};

class IFilesystemProvider {
public:
    virtual ~IFilesystemProvider() = default;
    virtual core::Result<bool> ValidateMount(
        const MountSnapshot& snapshot) const = 0;
};

struct FilesystemProviderRegistration {
    FilesystemProviderDescriptor descriptor;
    IFilesystemProvider* provider{nullptr};
};

class FilesystemProviderRegistry {
public:
    core::Result<bool> Register(FilesystemProviderDescriptor descriptor,
                                IFilesystemProvider& provider);
    core::Result<FilesystemProviderDescriptor> Describe(
        const std::string& provider_id) const;
    core::Result<IFilesystemProvider*> Resolve(
        const std::string& filesystem_type,
        FilesystemOperation operation) const;
    core::Result<bool> ValidateForOperation(
        const std::string& provider_id,
        const MountSnapshot& snapshot,
        FilesystemOperation operation) const;
    std::vector<FilesystemProviderDescriptor> List() const;
    bool Unregister(const std::string& provider_id);

private:
    mutable std::mutex mutex_;
    std::map<std::string, FilesystemProviderRegistration> providers_;
};

}  // namespace adamz::storage
