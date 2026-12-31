#include "adamz/core/capability_registry.h"

#include <utility>

namespace adamz::core {
namespace {
Error Invalid(std::string message) {
    return Error{ErrorCode::kInvalidArgument, std::move(message), "", false, false};
}
}  // namespace

Result<bool> CapabilityRegistry::Register(Capability capability) {
    if (capability.id.empty()) {
        return Result<bool>::Failure(Invalid("Capability ID must not be empty."));
    }
    if (capability.provider.empty()) {
        return Result<bool>::Failure(Invalid("Capability provider must not be empty."));
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (capabilities_.find(capability.id) != capabilities_.end()) {
        return Result<bool>::Failure(
            Error{ErrorCode::kResourceBusy,
                  "Capability ID is already registered; replacement is not implicit.",
                  "", false, false});
    }
    capabilities_.emplace(capability.id, std::move(capability));
    return Result<bool>::Success(true);
}

Result<Capability> CapabilityRegistry::Query(const CapabilityId& id) const {
    if (id.empty()) {
        return Result<Capability>::Failure(Invalid("Capability ID must not be empty."));
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = capabilities_.find(id);
    if (found == capabilities_.end()) {
        return Result<Capability>::Failure(
            Error{ErrorCode::kUnknownCapability, "Capability has not been registered.",
                  "", false, false});
    }
    return Result<Capability>::Success(found->second);
}

std::vector<Capability> CapabilityRegistry::List() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Capability> result;
    result.reserve(capabilities_.size());
    for (const auto& entry : capabilities_) {
        result.push_back(entry.second);
    }
    return result;
}

bool CapabilityRegistry::IsUsable(const CapabilityId& id, bool require_tested) const {
    const auto capability = Query(id);
    if (!capability.ok()) return false;

    const auto status = capability.value().status;
    if (status == CapabilityStatus::kSupportedTested) return true;
    return !require_tested && status == CapabilityStatus::kSupportedUntested;
}

}  // namespace adamz::core
