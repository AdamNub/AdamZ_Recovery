#pragma once

#include <cstdint>
#include <string>

#include "adamz/core/types.h"

namespace adamz::backup {

// Optional participant for mount-scoped backup subsystems. The lifecycle
// adapter invokes every participant using the same trusted opaque destination
// reference resolved from the exact configured mount-point allowlist.
class IBackupDestinationLifecycleParticipant {
public:
    virtual ~IBackupDestinationLifecycleParticipant() = default;
    virtual core::Result<std::uint32_t> OnDestinationMounted(
        const std::string& destination_reference) = 0;
    virtual core::Result<bool> OnDestinationUnmounting(
        const std::string& destination_reference) = 0;
};

}  // namespace adamz::backup
