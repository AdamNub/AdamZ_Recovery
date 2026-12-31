#include "adamz/backup/backup_destination_lifecycle_participant.h"

namespace adamz::backup {
namespace {
core::Error ParticipantFailure(const char* message) {
    return {core::ErrorCode::kRecoveryRequired, message,
            "backup-destination-lifecycle-set", false, true};
}
}

core::Result<std::uint32_t>
BackupDestinationLifecycleParticipantSet::OnDestinationMounted(
    const std::string& destination_reference) {
    std::size_t completed = 0;
    for (; completed < participants_.size(); ++completed) {
        auto* participant = participants_[completed];
        if (participant == nullptr) continue;
        core::Result<std::uint32_t> result =
            core::Result<std::uint32_t>::Failure(
                ParticipantFailure("Destination participant mount failed."));
        try {
            result = participant->OnDestinationMounted(destination_reference);
        } catch (...) {
            result = core::Result<std::uint32_t>::Failure(
                ParticipantFailure("Destination participant threw during mount."));
        }
        if (!result.ok()) {
            bool rollback_ok = true;
            while (completed > 0) {
                auto* previous = participants_[--completed];
                if (previous == nullptr) continue;
                try {
                    auto rollback =
                        previous->OnDestinationUnmounting(destination_reference);
                    rollback_ok = rollback_ok && rollback.ok() && rollback.value();
                } catch (...) {
                    rollback_ok = false;
                }
            }
            return core::Result<std::uint32_t>::Failure(
                rollback_ok ? result.error() : ParticipantFailure(
                    "Destination participant mount failed and rollback was incomplete."));
        }
    }
    return core::Result<std::uint32_t>::Success(
        static_cast<std::uint32_t>(participants_.size()));
}

core::Result<bool>
BackupDestinationLifecycleParticipantSet::OnDestinationUnmounting(
    const std::string& destination_reference) {
    bool all_ok = true;
    for (auto it = participants_.rbegin(); it != participants_.rend(); ++it) {
        if (*it == nullptr) continue;
        try {
            auto result = (*it)->OnDestinationUnmounting(destination_reference);
            all_ok = all_ok && result.ok() && result.value();
        } catch (...) {
            all_ok = false;
        }
    }
    if (!all_ok) {
        return core::Result<bool>::Failure(ParticipantFailure(
            "One or more destination participants could not quiesce; retry is required."));
    }
    return core::Result<bool>::Success(true);
}
}  // namespace adamz::backup
