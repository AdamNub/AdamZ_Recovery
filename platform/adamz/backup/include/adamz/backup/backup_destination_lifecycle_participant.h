#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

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

// Composes independent destination-scoped participants without coupling their
// responsibilities. Mounts are opened in order; unmount drains in reverse.
class BackupDestinationLifecycleParticipantSet final
    : public IBackupDestinationLifecycleParticipant {
public:
    explicit BackupDestinationLifecycleParticipantSet(
        std::vector<IBackupDestinationLifecycleParticipant*> participants)
        : participants_(std::move(participants)) {}
    core::Result<std::uint32_t> OnDestinationMounted(
        const std::string& destination_reference) override;
    core::Result<bool> OnDestinationUnmounting(
        const std::string& destination_reference) override;
private:
    std::vector<IBackupDestinationLifecycleParticipant*> participants_;
};

}  // namespace adamz::backup
