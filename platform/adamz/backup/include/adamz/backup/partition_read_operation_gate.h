#pragma once
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <mutex>
namespace adamz::backup {
class PartitionReadOperationGate final {
public:
 class Lease final {
 public:
  Lease() = default;
  explicit Lease(PartitionReadOperationGate* owner) : owner_(owner) {}
  ~Lease() { Reset(); }
  Lease(Lease&& other) noexcept : owner_(other.owner_) { other.owner_ = nullptr; }
  Lease& operator=(Lease&& other) noexcept {
   if (this != &other) { Reset(); owner_ = other.owner_; other.owner_ = nullptr; }
   return *this;
  }
  Lease(const Lease&) = delete;
  Lease& operator=(const Lease&) = delete;
  explicit operator bool() const { return owner_ != nullptr; }
  void Reset() noexcept;
 private:
  PartitionReadOperationGate* owner_{nullptr};
 };
 Lease TryAcquire();
 bool CloseAndDrain(std::chrono::milliseconds timeout);
 bool Open();
 std::size_t active_operations() const;
private:
 friend class Lease;
 void Release() noexcept;
 mutable std::mutex mutex_;
 std::condition_variable drained_;
 std::size_t active_{0};
 bool accepting_{true};
};
}