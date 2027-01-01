#include "adamz/diagnostics/rom_diagnostics_agent.h"

#include <algorithm>
#include <limits>
#include <string>
#include <utility>
#include <unordered_map>

namespace adamz::diagnostics {
namespace {
std::string MakeRecordId(const std::string& session, std::uint64_t sequence) {
    // UUID-shaped boot IDs (36 bytes) plus a separator and uint64 sequence
    // fit within AZDR's 64-byte record identifier limit. Preserve the full
    // session ID: truncating it can collide across distinct boot attempts.
    if (session.empty() || session.size() > 43) return {};
    return session + "-" + std::to_string(sequence);
}
}  // namespace

RomDiagnosticsAgent::RomDiagnosticsAgent(
        PosixRomDiagnosticSpool& spool,
        const IRomDiagnosticsIdentityProvider& identity,
        const IRomDiagnosticsClock& clock)
    : spool_(spool), identity_provider_(identity), clock_(clock) {}

bool RomDiagnosticsAgent::StartBootAttempt() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (started_) return false;
    RomDiagnosticsIdentity identity;
    if (!identity_provider_.ReadIdentity(&identity) ||
        identity.rom_install_id.empty() || identity.rom_fingerprint.empty() ||
        identity.boot_session_id.empty() || identity.boot_session_id.size() > 43 ||
        !spool_.Initialize()) return false;

    std::vector<RomDiagnosticRecord> existing;
    if (!spool_.ReadAll(&existing, PosixRomDiagnosticSpool::kMaxRecords))
        return false;
    struct PriorSession {
        std::uint64_t maximum_sequence{0};
        bool started{false};
        bool terminal{false};
        std::string install_id;
        std::string fingerprint;
    };
    std::unordered_map<std::string, PriorSession> prior_sessions;
    std::uint64_t maximum_sequence = 0;
    for (const auto& record : existing) {
        if (record.boot_session_id == identity.boot_session_id)
            maximum_sequence = std::max(maximum_sequence, record.sequence);
        auto& prior = prior_sessions[record.boot_session_id];
        prior.maximum_sequence = std::max(prior.maximum_sequence, record.sequence);
        if (prior.install_id.empty()) prior.install_id = record.rom_install_id;
        if (prior.fingerprint.empty()) prior.fingerprint = record.rom_fingerprint;
        if (record.type == RomDiagnosticRecordType::kBootStart) prior.started = true;
        if (record.type == RomDiagnosticRecordType::kBootComplete ||
            record.type == RomDiagnosticRecordType::kBootFailure) prior.terminal = true;
    }
    if (maximum_sequence == std::numeric_limits<std::uint64_t>::max()) return false;
    const auto current = prior_sessions.find(identity.boot_session_id);
    const bool resume_current = current != prior_sessions.end() &&
                                current->second.started && !current->second.terminal;
    const bool resume_completed = current != prior_sessions.end() &&
                                  current->second.started && current->second.terminal &&
                                  std::any_of(existing.begin(), existing.end(),
                                      [&](const RomDiagnosticRecord& record) {
                                          return record.boot_session_id == identity.boot_session_id &&
                                                 record.type == RomDiagnosticRecordType::kBootComplete;
                                      });
    if (current != prior_sessions.end() && current->second.terminal &&
        !resume_completed) return false;

    // A prior boot_start without boot_complete is evidence of an interrupted
    // boot attempt. Mark it on the next boot, but never infer a specific cause.
    // The current session is excluded so restarting this agent is idempotent.
    static const std::uint8_t interrupted[] =
        "Previous boot attempt ended without a boot_complete record; cause unknown";
    for (const auto& entry : prior_sessions) {
        const auto& session_id = entry.first;
        const auto& prior = entry.second;
        if (session_id.empty() || session_id == identity.boot_session_id ||
            !prior.started || prior.terminal) continue;
        if (prior.maximum_sequence == std::numeric_limits<std::uint64_t>::max())
            return false;
        RomDiagnosticRecord failure;
        failure.type = RomDiagnosticRecordType::kBootFailure;
        failure.record_id = MakeRecordId(session_id, prior.maximum_sequence + 1);
        if (failure.record_id.empty()) return false;
        failure.timestamp_unix_ms = clock_.NowUnixMilliseconds();
        // Monotonic clocks reset across boots; do not misattribute the current
        // boot's elapsed time to the previous session.
        failure.monotonic_elapsed_ms = 0;
        failure.rom_install_id = prior.install_id;
        failure.rom_fingerprint = prior.fingerprint;
        failure.boot_session_id = session_id;
        failure.sequence = prior.maximum_sequence + 1;
        failure.source = "agent";
        failure.payload.assign(interrupted, interrupted + sizeof(interrupted) - 1);
        if (!spool_.Append(failure)) return false;
    }

    identity_ = std::move(identity);
    next_sequence_ = maximum_sequence + 1;
    started_ = true;
    if (resume_current) {
        active_ = true;
        return true;
    }
    if (resume_completed) {
        active_ = false;
        return true;
    }
    if (!AppendLocked(RomDiagnosticRecordType::kBootStart, "init", {})) {
        started_ = false;
        return false;
    }
    active_ = true;
    return true;
}

bool RomDiagnosticsAgent::RecordBootComplete() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_) return false;
    if (!AppendLocked(RomDiagnosticRecordType::kBootComplete, "init", {}))
        return false;
    active_ = false;
    return true;
}

bool RomDiagnosticsAgent::RecordBootFailure(
        const std::vector<std::uint8_t>& evidence) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_) return false;
    if (!AppendLocked(RomDiagnosticRecordType::kBootFailure, "agent", evidence))
        return false;
    active_ = false;
    return true;
}

bool RomDiagnosticsAgent::RecordCapture(
        RomDiagnosticRecordType type, const std::string& source,
        const std::vector<std::uint8_t>& payload) {
    std::lock_guard<std::mutex> lock(mutex_);
    // Capture continues after boot_complete so crashes and service failures
    // later in the same Android session remain diagnosable. A terminal
    // boot_failure, however, disables further writes.
    if (!started_ || (!active_ && !identity_.boot_session_id.size())) return false;
    switch (type) {
        case RomDiagnosticRecordType::kLogSnapshot:
        case RomDiagnosticRecordType::kTombstone:
        case RomDiagnosticRecordType::kServiceFailure:
        case RomDiagnosticRecordType::kPstoreReference:
        case RomDiagnosticRecordType::kAgentStatus:
            return AppendLocked(type, source, payload);
        default:
            return false;
    }
}

bool RomDiagnosticsAgent::AppendLocked(
        RomDiagnosticRecordType type, const std::string& source,
        const std::vector<std::uint8_t>& payload) {
    if (next_sequence_ == 0 || next_sequence_ == std::numeric_limits<std::uint64_t>::max() ||
        payload.size() > RomDiagnosticRecordCodec::kMaxPayloadBytes) return false;
    RomDiagnosticRecord record;
    record.type = type;
    record.record_id = MakeRecordId(identity_.boot_session_id, next_sequence_);
    if (record.record_id.empty()) return false;
    record.timestamp_unix_ms = clock_.NowUnixMilliseconds();
    record.monotonic_elapsed_ms = clock_.NowMonotonicMilliseconds();
    record.rom_install_id = identity_.rom_install_id;
    record.rom_fingerprint = identity_.rom_fingerprint;
    record.boot_session_id = identity_.boot_session_id;
    record.sequence = next_sequence_;
    record.source = source;
    record.payload = payload;
    if (!spool_.Append(record)) return false;
    ++next_sequence_;
    return true;
}

bool RomDiagnosticsAgent::active() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return active_;
}

std::uint64_t RomDiagnosticsAgent::next_sequence() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return next_sequence_;
}

}  // namespace adamz::diagnostics
