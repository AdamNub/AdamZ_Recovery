#include "adamz/backup/partition_read_operation_gate.h"
namespace adamz::backup {
void PartitionReadOperationGate::Lease::Reset() noexcept {
 if (!owner_) return;
 auto* owner = owner_; owner_ = nullptr; owner->Release();
}
PartitionReadOperationGate::Lease PartitionReadOperationGate::TryAcquire() {
 std::lock_guard<std::mutex> lock(mutex_);
 if (!accepting_) return {};
 ++active_; return Lease(this);
}
bool PartitionReadOperationGate::CloseAndDrain(std::chrono::milliseconds timeout) {
 if (timeout.count() < 0) return false;
 std::unique_lock<std::mutex> lock(mutex_);
 accepting_ = false;
 return drained_.wait_for(lock, timeout, [this] { return active_ == 0; });
}
bool PartitionReadOperationGate::Open() {
 std::lock_guard<std::mutex> lock(mutex_);
 if (active_ != 0) return false;
 accepting_ = true; return true;
}
std::size_t PartitionReadOperationGate::active_operations() const {
 std::lock_guard<std::mutex> lock(mutex_); return active_;
}
void PartitionReadOperationGate::Release() noexcept {
 std::lock_guard<std::mutex> lock(mutex_);
 if (active_ != 0) --active_;
 if (active_ == 0) drained_.notify_all();
}
}