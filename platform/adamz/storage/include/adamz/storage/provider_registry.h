#pragma once

#include <map>
#include <mutex>
#include <string>

#include "adamz/storage/storage.h"

namespace adamz::storage {

struct StorageProviderDescriptor {
    std::string provider_id;
    std::string display_name;
    bool supports_listing{false};
    bool supports_metadata{false};
    bool supports_copy{false};
    bool supports_delete{false};
    bool read_only{true};
};

struct RegisteredStorageProvider {
    StorageProviderDescriptor descriptor;
    IStorageService* service{nullptr};
};

// Non-owning registry. Provider lifetime must exceed registry use.
// This registry discovers providers; it does not grant operation authority.
class StorageProviderRegistry {
public:
    core::Result<bool> Register(StorageProviderDescriptor descriptor,
                                IStorageService& service);
    core::Result<StorageProviderDescriptor> Describe(
        const std::string& provider_id) const;
    core::Result<IStorageService*> Resolve(
        const StorageLocation& location) const;
    bool Unregister(const std::string& provider_id);

private:
    mutable std::mutex mutex_;
    std::map<std::string, RegisteredStorageProvider> providers_;
};

}  // namespace adamz::storage
