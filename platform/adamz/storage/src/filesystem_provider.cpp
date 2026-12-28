#include "adamz/storage/filesystem_provider.h"

#include <utility>

namespace adamz::storage {
namespace {
core::Error Invalid(const std::string& message) {
    return core::Error{core::ErrorCode::kInvalidArgument, message, "", false, false};
}
core::Error Missing(const std::string& message) {
    return core::Error{core::ErrorCode::kTargetNotFound, message, "", false, false};
}
core::Error Denied(const std::string& message) {
    return core::Error{core::ErrorCode::kPolicyDenied, message, "", false, false};
}
bool Supports(const FilesystemProviderDescriptor& d, FilesystemOperation op) {
    switch (op) {
        case FilesystemOperation::kList: return d.supports_list;
        case FilesystemOperation::kReadMetadata: return d.supports_metadata;
        case FilesystemOperation::kReadFile: return d.supports_read;
        case FilesystemOperation::kWriteFile: return d.supports_write;
        case FilesystemOperation::kFormat: return d.supports_format;
    }
    return false;
}
}  // namespace

core::Result<bool> FilesystemProviderRegistry::Register(
    FilesystemProviderDescriptor descriptor, IFilesystemProvider& provider) {
    if (descriptor.provider_id.empty() || descriptor.filesystem_type.empty() ||
        descriptor.display_name.empty() || descriptor.provider_id.size() > 128 ||
        descriptor.filesystem_type.size() > 64 || descriptor.display_name.size() > 128) {
        return core::Result<bool>::Failure(
            Invalid("Filesystem provider identity and display metadata are required and bounded."));
    }
    if (!descriptor.supports_list && !descriptor.supports_metadata &&
        !descriptor.supports_read && !descriptor.supports_write &&
        !descriptor.supports_format) {
        return core::Result<bool>::Failure(
            Invalid("Filesystem provider must advertise at least one operation."));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (providers_.find(descriptor.provider_id) != providers_.end()) {
        return core::Result<bool>::Failure(
            Invalid("Filesystem provider ID is already registered."));
    }
    const auto id = descriptor.provider_id;
    providers_.emplace(id, FilesystemProviderRegistration{
        std::move(descriptor), &provider});
    return core::Result<bool>::Success(true);
}

core::Result<FilesystemProviderDescriptor> FilesystemProviderRegistry::Describe(
    const std::string& provider_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = providers_.find(provider_id);
    if (provider_id.empty() || found == providers_.end()) {
        return core::Result<FilesystemProviderDescriptor>::Failure(
            Missing("Filesystem provider is not registered."));
    }
    return core::Result<FilesystemProviderDescriptor>::Success(found->second.descriptor);
}

core::Result<IFilesystemProvider*> FilesystemProviderRegistry::Resolve(
    const std::string& filesystem_type, FilesystemOperation operation) const {
    if (filesystem_type.empty()) {
        return core::Result<IFilesystemProvider*>::Failure(
            Invalid("Filesystem type is required."));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& item : providers_) {
        if (item.second.descriptor.filesystem_type == filesystem_type &&
            Supports(item.second.descriptor, operation)) {
            return core::Result<IFilesystemProvider*>::Success(item.second.provider);
        }
    }
    return core::Result<IFilesystemProvider*>::Failure(
        Missing("No registered provider supports the requested filesystem operation."));
}

core::Result<bool> FilesystemProviderRegistry::ValidateForOperation(
    const std::string& provider_id, const MountSnapshot& snapshot,
    FilesystemOperation operation) const {
    IFilesystemProvider* provider = nullptr;
    FilesystemProviderDescriptor descriptor;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = providers_.find(provider_id);
        if (provider_id.empty() || found == providers_.end()) {
            return core::Result<bool>::Failure(
                Missing("Filesystem provider is not registered."));
        }
        descriptor = found->second.descriptor;
        provider = found->second.provider;
    }

    if (!Supports(descriptor, operation)) {
        return core::Result<bool>::Failure(
            Denied("Filesystem provider does not advertise this operation."));
    }
    if (snapshot.filesystem_type != descriptor.filesystem_type) {
        return core::Result<bool>::Failure(
            Denied("Mounted filesystem type does not match provider."));
    }
    if (descriptor.requires_mounted_volume &&
        snapshot.state != MountState::kMountedReadOnly &&
        snapshot.state != MountState::kMountedReadWrite) {
        return core::Result<bool>::Failure(
            Denied("Filesystem operation requires a mounted volume."));
    }
    if ((operation == FilesystemOperation::kWriteFile ||
         operation == FilesystemOperation::kFormat) &&
        snapshot.state != MountState::kMountedReadWrite) {
        return core::Result<bool>::Failure(
            Denied("Mutating filesystem operation requires a read-write mount."));
    }
    if (operation == FilesystemOperation::kFormat) {
        return core::Result<bool>::Failure(
            Denied("Formatting is not delegated through the mounted filesystem provider interface."));
    }
    return provider->ValidateMount(snapshot);
}

std::vector<FilesystemProviderDescriptor> FilesystemProviderRegistry::List() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<FilesystemProviderDescriptor> result;
    result.reserve(providers_.size());
    for (const auto& item : providers_) result.push_back(item.second.descriptor);
    return result;
}

bool FilesystemProviderRegistry::Unregister(const std::string& provider_id) {
    if (provider_id.empty()) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    return providers_.erase(provider_id) == 1;
}

}  // namespace adamz::storage
