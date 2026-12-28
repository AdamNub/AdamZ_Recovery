#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::core {

struct OperationJournalEvent {
    std::uint64_t sequence{0};
    std::uint64_t timestamp_unix_seconds{0};
    OperationId operation_id;
    std::string actor_id;
    std::string event_type;
    OperationState state{OperationState::kCreated};
    std::string summary;
    std::string diagnostic_code;
};

struct JournalIntegrityReport {
    bool valid{false};
    std::uint64_t event_count{0};
    std::uint64_t first_sequence{0};
    std::uint64_t last_sequence{0};
    std::string detail;
};

// Append-only in-memory journal for host integration and UI history.
// Durable storage, cryptographic integrity and crash recovery are separate
// adapters and are deliberately not implied by this implementation.
class OperationJournal {
public:
    Result<OperationJournalEvent> Append(OperationJournalEvent event);
    Result<std::vector<OperationJournalEvent>> ReadOperation(
        const OperationId& operation_id) const;
    std::vector<OperationJournalEvent> ReadAll() const;
    JournalIntegrityReport VerifySequence() const;

private:
    static bool IsValidEvent(const OperationJournalEvent& event);
    mutable std::mutex mutex_;
    std::vector<OperationJournalEvent> events_;
    std::map<OperationId, std::uint64_t> last_timestamp_by_operation_;
    std::uint64_t next_sequence_{1};
};

}  // namespace adamz::core
