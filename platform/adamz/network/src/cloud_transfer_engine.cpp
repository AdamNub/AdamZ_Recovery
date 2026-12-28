#include "adamz/network/cloud_transfer_engine.h"

#include <algorithm>
#include <cctype>
#include <limits>

namespace adamz::network {
namespace {
core::Error Error(core::ErrorCode code, const std::string& message,
                  bool retryable = false) {
    return {code, message, "cloud-transfer", retryable, false};
}
}

bool CloudTransferEngine::SafeId(const std::string& value, std::size_t max_bytes) {
    if (value.empty() || value.size() > max_bytes) return false;
    for (unsigned char c : value) {
        if (!(std::isalnum(c) || c == '_' || c == '-' || c == '.' || c == ':'))
            return false;
    }
    return true;
}

bool CloudTransferEngine::Sha256(const std::string& value) {
    if (value.size() != 64) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return std::isxdigit(c) != 0;
    });
}

core::Result<bool> CloudTransferEngine::RegisterProvider(
    const std::string& provider_id, ICloudStorageProvider& provider) {
    if (!SafeId(provider_id, 64))
        return core::Result<bool>::Failure(Error(core::ErrorCode::kInvalidArgument,
                                                 "invalid provider ID"));
    std::lock_guard<std::mutex> lock(mutex_);
    if (providers_.count(provider_id))
        return core::Result<bool>::Failure(Error(core::ErrorCode::kInvalidArgument,
                                                 "provider already registered"));
    providers_.emplace(provider_id, &provider);
    return core::Result<bool>::Success(true);
}

core::Result<CloudTransferEngine::Job*> CloudTransferEngine::FindLocked(
    const std::string& id) {
    auto it = jobs_.find(id);
    if (it == jobs_.end())
        return core::Result<Job*>::Failure(Error(core::ErrorCode::kTargetNotFound,
                                                 "transfer not found"));
    return core::Result<Job*>::Success(&it->second);
}
core::Result<const CloudTransferEngine::Job*> CloudTransferEngine::FindLocked(
    const std::string& id) const {
    auto it = jobs_.find(id);
    if (it == jobs_.end())
        return core::Result<const Job*>::Failure(Error(core::ErrorCode::kTargetNotFound,
                                                       "transfer not found"));
    return core::Result<const Job*>::Success(&it->second);
}

core::Result<TransferSnapshot> CloudTransferEngine::Queue(const TransferRequest& r) {
    if (!SafeId(r.provider_id, 64) || !SafeId(r.opaque_account_reference, 512) ||
        !SafeId(r.opaque_session_id, 256) ||
        !SafeId(r.opaque_local_object_reference, 512) ||
        !SafeId(r.opaque_remote_object_reference, 512) ||
        r.total_bytes == 0 || r.chunk_bytes == 0 ||
        r.chunk_bytes > 16ULL * 1024 * 1024 || !Sha256(r.expected_sha256))
        return core::Result<TransferSnapshot>::Failure(
            Error(core::ErrorCode::kInvalidArgument, "invalid transfer request"));
    std::lock_guard<std::mutex> lock(mutex_);
    auto provider = providers_.find(r.provider_id);
    if (provider == providers_.end())
        return core::Result<TransferSnapshot>::Failure(
            Error(core::ErrorCode::kUnsupportedCapability, "cloud provider unavailable"));
    const auto caps = provider->second->Capabilities();
    if ((r.direction == TransferDirection::kUpload && !caps.upload) ||
        (r.direction == TransferDirection::kDownload && !caps.download))
        return core::Result<TransferSnapshot>::Failure(
            Error(core::ErrorCode::kUnsupportedCapability, "transfer direction unsupported"));
    const std::string id = "transfer-" + std::to_string(next_id_++);
    TransferSnapshot snapshot{id, r.provider_id, r.direction, TransferState::kQueued,
                              r.total_bytes, 0, 0, {}};
    jobs_.emplace(id, Job{r, snapshot});
    return core::Result<TransferSnapshot>::Success(snapshot);
}

core::Result<TransferSnapshot> CloudTransferEngine::Step(const std::string& id) {
    TransferRequest request;
    std::uint64_t offset = 0;
    ICloudStorageProvider* provider = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto found = FindLocked(id);
        if (!found.ok()) return core::Result<TransferSnapshot>::Failure(found.error());
        Job& job = *found.value();
        if (job.snapshot.state != TransferState::kQueued &&
            job.snapshot.state != TransferState::kRunning)
            return core::Result<TransferSnapshot>::Failure(
                Error(core::ErrorCode::kInvalidStateTransition, "transfer is not runnable"));
        provider = providers_.at(job.request.provider_id);
        request = job.request;
        offset = job.snapshot.transferred_bytes;
        job.snapshot.state = TransferState::kRunning;
        ++job.snapshot.attempts;
    }
    const std::uint64_t remaining = request.total_bytes - offset;
    auto result = provider->TransferChunk(request, offset,
                                          std::min(request.chunk_bytes, remaining));
    std::lock_guard<std::mutex> lock(mutex_);
    auto found = FindLocked(id);
    if (!found.ok()) return core::Result<TransferSnapshot>::Failure(found.error());
    Job& job = *found.value();
    if (!result.ok()) {
        job.snapshot.state = TransferState::kFailed;
        job.snapshot.diagnostic_code = "provider_chunk_failed";
        return core::Result<TransferSnapshot>::Failure(result.error());
    }
    const auto& chunk = result.value();
    if (chunk.bytes_transferred == 0 || chunk.bytes_transferred > remaining ||
        chunk.bytes_transferred > request.chunk_bytes ||
        (chunk.complete && (offset + chunk.bytes_transferred != request.total_bytes ||
                            !Sha256(chunk.verified_sha256) ||
                            chunk.verified_sha256 != request.expected_sha256)) ||
        (!chunk.complete && offset + chunk.bytes_transferred == request.total_bytes)) {
        job.snapshot.state = TransferState::kFailed;
        job.snapshot.diagnostic_code = "invalid_chunk_or_integrity";
        return core::Result<TransferSnapshot>::Failure(
            Error(core::ErrorCode::kIntegrityFailure, "provider returned invalid progress or digest"));
    }
    job.snapshot.transferred_bytes += chunk.bytes_transferred;
    if (chunk.complete) job.snapshot.state = TransferState::kCompleted;
    else job.snapshot.state = TransferState::kRunning;
    return core::Result<TransferSnapshot>::Success(job.snapshot);
}

core::Result<TransferSnapshot> CloudTransferEngine::Pause(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto f = FindLocked(id); if (!f.ok()) return core::Result<TransferSnapshot>::Failure(f.error());
    auto& s = f.value()->snapshot;
    if (s.state != TransferState::kQueued && s.state != TransferState::kRunning)
        return core::Result<TransferSnapshot>::Failure(Error(core::ErrorCode::kInvalidStateTransition, "cannot pause transfer"));
    s.state = TransferState::kPaused; return core::Result<TransferSnapshot>::Success(s);
}
core::Result<TransferSnapshot> CloudTransferEngine::Resume(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto f = FindLocked(id); if (!f.ok()) return core::Result<TransferSnapshot>::Failure(f.error());
    auto& s = f.value()->snapshot;
    if (s.state != TransferState::kPaused)
        return core::Result<TransferSnapshot>::Failure(Error(core::ErrorCode::kInvalidStateTransition, "transfer is not paused"));
    s.state = TransferState::kQueued; return core::Result<TransferSnapshot>::Success(s);
}
core::Result<TransferSnapshot> CloudTransferEngine::Retry(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto f = FindLocked(id); if (!f.ok()) return core::Result<TransferSnapshot>::Failure(f.error());
    auto& s = f.value()->snapshot;
    if (s.state != TransferState::kFailed || s.transferred_bytes >= s.total_bytes)
        return core::Result<TransferSnapshot>::Failure(Error(core::ErrorCode::kInvalidStateTransition, "transfer is not retryable"));
    s.state = TransferState::kQueued; s.diagnostic_code.clear();
    return core::Result<TransferSnapshot>::Success(s);
}
core::Result<TransferSnapshot> CloudTransferEngine::Cancel(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto f = FindLocked(id); if (!f.ok()) return core::Result<TransferSnapshot>::Failure(f.error());
    auto& s = f.value()->snapshot;
    if (s.state == TransferState::kCompleted || s.state == TransferState::kCancelled)
        return core::Result<TransferSnapshot>::Failure(Error(core::ErrorCode::kInvalidStateTransition, "terminal transfer"));
    s.state = TransferState::kCancelled; return core::Result<TransferSnapshot>::Success(s);
}
core::Result<TransferSnapshot> CloudTransferEngine::Inspect(const std::string& id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto f = FindLocked(id); if (!f.ok()) return core::Result<TransferSnapshot>::Failure(f.error());
    return core::Result<TransferSnapshot>::Success(f.value()->snapshot);
}
std::vector<TransferSnapshot> CloudTransferEngine::Snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<TransferSnapshot> out; out.reserve(jobs_.size());
    for (const auto& pair : jobs_) out.push_back(pair.second.snapshot);
    return out;
}
}  // namespace adamz::network
