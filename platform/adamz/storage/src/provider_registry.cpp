#include "adamz/storage/provider_registry.h"

#include <utility>

namespace adamz::storage {
namespace {
core::Error Invalid(const std::string& message) {
    return core::Error{core::ErrorCode::kInvalidArgument, message, "", false, false};
}
core::Error Missing(const std::string& message) {
    return core::Error{core::ErrorCode::kTargetNotFound, message, "", false, false};
}
}  // namespace

core::Result<bool> StorageProviderRegistry::Register(
    StorageProviderDescriptor descriptor, IStorageService& service) {
    if (descriptor.provider_id.empty() || descriptor.display_name.empty()) {
        return core::Result<bool>::Failure(
            Invalid("Provider ID and display name are required."));
    }
    if (descriptor.read_only &&
        (descriptor.supports_copy || descriptor.supports_delete)) {
        return core::Result<bool>::Failure(
            Invalid("A read-only provider cannot advertise copy or delete support."));
    }
    if (!descriptor.supports_listing && !descriptor.supports_metadata &&
        !descriptor.supports_copy && !descriptor.supports_delete) {
        return core::Result<bool>::Failure(
            Invalid("Provider must advertise at least one supported operation."));
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (providers_.find(descriptor.provider_id) != providers_.end()) {
        return core::Result<bool>::Failure(
            Invalid("Storage provider ID is already registered."));
    }
    const auto id = descriptor.provider_id;
    providers_.emplace(id, RegisteredStorageProvider{
        std::move(descriptor), &service});
    return core::Result<bool>::Success(true);
}

core::Result<StorageProviderDescriptor> StorageProviderRegistry::Describe(
    const std::string& provider_id) const {
    if (provider_id.empty()) {
        return core::Result<StorageProviderDescriptor>::Failure(
            Invalid("Provider ID is required."));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = providers_.find(provider_id);
    if (found == providers_.end()) {
        return core::Result<StorageProviderDescriptor>::Failure(
            Missing("Storage provider is not registered."));
    }
    return core::Result<StorageProviderDescriptor>::Success(
        found->second.descriptor);
}

core::Result<IStorageService*> StorageProviderRegistry::Resolve(
    const StorageLocation& location) const {
    if (location.provider_id.empty() || location.opaque_location_id.empty()) {
        return core::Result<IStorageService*>::Failure(
            Invalid("Provider ID and opaque location ID are required."));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = providers_.find(location.provider_id);
    if (found == providers_.end()) {
        return core::Result<IStorageService*>::Failure(
            Missing("Storage provider is not registered."));
    }
    return core::Result<IStorageService*>::Success(found->second.service);
}

bool StorageProviderRegistry::Unregister(const std::string& provider_id) {
    if (provider_id.empty()) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    return providers_.erase(provider_id) == 1;
}

}  // namespace adamz::storage
