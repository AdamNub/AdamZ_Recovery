#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::network {

enum class TransferDirection { kUpload, kDownload };
enum class TransferState { kQueued, kRunning, kPaused, kCompleted, kFailed, kCancelled };

struct CloudProviderCapabilities {
    bool browse{false};
    bool upload{false};
    bool download{false};
    bool delete_object{false};
};

struct TransferRequest {
    std::string provider_id;
    std::string opaque_account_reference;
    std::string opaque_session_id;
    std::string opaque_local_object_reference;
    std::string opaque_remote_object_reference;
    TransferDirection direction{TransferDirection::kDownload};
    std::uint64_t total_bytes{0};
    std::uint64_t chunk_bytes{1024 * 1024};
    std::string expected_sha256;
};

struct TransferChunkResult {
    std::uint64_t bytes_transferred{0};
    bool complete{false};
    std::string verified_sha256;
};

class ICloudStorageProvider {
public:
    virtual ~ICloudStorageProvider() = default;
    virtual CloudProviderCapabilities Capabilities() const = 0;
    virtual core::Result<TransferChunkResult> TransferChunk(
        const TransferRequest& request, std::uint64_t offset,
        std::uint64_t maximum_bytes) = 0;
};

struct TransferSnapshot {
    std::string transfer_id;
    std::string provider_id;
    TransferDirection direction{TransferDirection::kDownload};
    TransferState state{TransferState::kQueued};
    std::uint64_t total_bytes{0};
    std::uint64_t transferred_bytes{0};
    std::uint32_t attempts{0};
    std::string diagnostic_code;
};

// Orchestration contract only: providers own credentials and I/O. Each Step()
// delegates one bounded chunk; no local paths or secret material are accepted.
class CloudTransferEngine final {
public:
    core::Result<bool> RegisterProvider(const std::string& provider_id,
                                        ICloudStorageProvider& provider);
    core::Result<TransferSnapshot> Queue(const TransferRequest& request);
    core::Result<TransferSnapshot> Step(const std::string& transfer_id);
    core::Result<TransferSnapshot> Pause(const std::string& transfer_id);
    core::Result<TransferSnapshot> Resume(const std::string& transfer_id);
    core::Result<TransferSnapshot> Retry(const std::string& transfer_id);
    core::Result<TransferSnapshot> Cancel(const std::string& transfer_id);
    core::Result<TransferSnapshot> Inspect(const std::string& transfer_id) const;
    std::vector<TransferSnapshot> Snapshot() const;

private:
    struct Job { TransferRequest request; TransferSnapshot snapshot; };
    static bool SafeId(const std::string& value, std::size_t max_bytes);
    static bool Sha256(const std::string& value);
    core::Result<Job*> FindLocked(const std::string& transfer_id);
    core::Result<const Job*> FindLocked(const std::string& transfer_id) const;

    mutable std::mutex mutex_;
    std::map<std::string, ICloudStorageProvider*> providers_;
    std::map<std::string, Job> jobs_;
    std::uint64_t next_id_{1};
};

}  // namespace adamz::network
