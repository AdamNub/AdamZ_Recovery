#pragma once

#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::core {

// Thread-safe registry. Unknown capabilities are never treated as supported.
class CapabilityRegistry {
public:
    Result<bool> Register(Capability capability);
    Result<Capability> Query(const CapabilityId& id) const;
    std::vector<Capability> List() const;
    bool IsUsable(const CapabilityId& id, bool require_tested = true) const;

private:
    mutable std::mutex mutex_;
    std::map<CapabilityId, Capability> capabilities_;
};

}  // namespace adamz::core
