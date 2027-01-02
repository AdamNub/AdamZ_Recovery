#include "adamz/backup/authorization_backup_create_approval_gate.h"
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <cassert>
#include <thread>
#include <cstdint>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <vector>
using namespace adamz;
namespace {
class Session final : public backup::IBackupDigestSession {
public:
 core::Result<bool> Update(const std::vector<std::uint8_t>& bytes) override {
  for (auto byte : bytes) for (std::size_t i=0;i<4;++i) {
   hashes_[i] ^= static_cast<std::uint64_t>(byte) + i*17U;
   hashes_[i] *= 1099511628211ULL;
  }
  return core::Result<bool>::Success(true);
 }
 core::Result<std::string> Finish() override {
  std::ostringstream out; out<<std::hex<<std::setfill('0');
  for(auto hash:hashes_) out<<std::setw(16)<<hash;
  return core::Result<std::string>::Success(out.str());
 }
private:
 std::uint64_t hashes_[4]{1469598103934665603ULL,7809847782465536322ULL,9650029242287828579ULL,2870177450012600261ULL};
};
class Digests final : public backup::IBackupDigestProvider {
public:
 bool throw_on_create{false};
 core::Result<std::unique_ptr<backup::IBackupDigestSession>> CreateSha256() override {
  if(throw_on_create) throw 1;
  return core::Result<std::unique_ptr<backup::IBackupDigestSession>>::Success(std::make_unique<Session>());
 }
};
class Presence final : public security::ITrustedUserPresenceVerifier {
public:
 bool throw_on_verify{false}; std::atomic<int> calls{0};
 std::mutex block_mutex; std::condition_variable block_cv; bool block{false}; bool entered{false}; bool release{false};
 core::Result<bool> VerifyAndConsume(const security::ApprovalScope& scope,const std::string& evidence,std::uint64_t now) override {
  ++calls;
  if(throw_on_verify) throw 1;
  { std::unique_lock<std::mutex> lock(block_mutex); if(block) { entered=true; block_cv.notify_all(); block_cv.wait(lock,[&]{return release;}); } }
  assert(scope.caller_id=="adamz.partition-backup");
  assert(scope.operation_type=="partition-backup-create");
  assert(!evidence.empty() && now!=0);
  return core::Result<bool>::Success(true);
 }
};
class Clock final : public security::ITrustedMonotonicClock {
public:
 std::uint64_t now{10}; bool throw_on_read{false};
 std::uint64_t NowSeconds() const override { if(throw_on_read) throw 1; return now; }
};
}
int main() {
 Presence presence; Clock clock; security::AuthorizationRegistry registry(presence,clock); Digests digests;
 backup::AuthorizationBackupCreateApprovalGate gate(registry,digests);
 const std::vector<std::string> names{"boot","vendor_boot"};
 auto scope=gate.BuildApprovalScope("verified-device",7,names,"storage:one"); assert(scope.ok());
 auto dest=gate.BuildApprovalScope("verified-device",7,names,"storage:two");
 auto part=gate.BuildApprovalScope("verified-device",7,{"boot","vendor_booT"},"storage:one");
 auto device=gate.BuildApprovalScope("verified-devicf",7,names,"storage:one");
 auto generation=gate.BuildApprovalScope("verified-device",8,names,"storage:one");
 assert(dest.ok()&&part.ok()&&device.ok()&&generation.ok());
 assert(scope.value().parameters_fingerprint!=dest.value().parameters_fingerprint);
 assert(scope.value().parameters_fingerprint!=part.value().parameters_fingerprint);
 assert(scope.value().parameters_fingerprint!=device.value().parameters_fingerprint);
 assert(scope.value().parameters_fingerprint!=generation.value().parameters_fingerprint);
 assert(scope.value().target!=dest.value().target);
 scope.value().expires_at_monotonic_seconds=20;
 assert(registry.RegisterApproval("grant-1",scope.value(),"trusted-evidence").ok());
 const int verifier_calls_after_registration = presence.calls.load();
 assert(!registry.RegisterApproval("grant-1",scope.value(),"second-evidence").ok());
 assert(presence.calls.load() == verifier_calls_after_registration);
 assert(!gate.ConsumeCreateApproval("grant-1","verified-device",8,names,"storage:one").ok());
 assert(!gate.ConsumeCreateApproval("grant-1","verified-device",7,names,"storage:two").ok());
 assert(!gate.ConsumeCreateApproval("grant-1","verified-device",7,{"boot","vendor_booT"},"storage:one").ok());
 assert(gate.ConsumeCreateApproval("grant-1","verified-device",7,names,"storage:one").ok());
 assert(!gate.ConsumeCreateApproval("grant-1","verified-device",7,names,"storage:one").ok());
 auto expiring=gate.BuildApprovalScope("verified-device",7,names,"storage:expiry"); assert(expiring.ok());
 expiring.value().expires_at_monotonic_seconds=11;
 assert(registry.RegisterApproval("grant-expired",expiring.value(),"trusted-evidence-2").ok());
 clock.now=11;
 auto expired=gate.ConsumeCreateApproval("grant-expired","verified-device",7,names,"storage:expiry");
 assert(!expired.ok()&&expired.error().code==core::ErrorCode::kAuthorizationExpired);
 clock.now=10;
 assert(!gate.BuildApprovalScope("verified-device",7,{"boot","boot"},"storage:one").ok());
 assert(!gate.BuildApprovalScope("verified-device",7,{"../boot"},"storage:one").ok());
 assert(!gate.BuildApprovalScope("",7,names,"storage:one").ok());
 digests.throw_on_create=true;
 assert(!gate.BuildApprovalScope("verified-device",7,names,"storage:one").ok());
 digests.throw_on_create=false;
 presence.throw_on_verify=true;
 auto throwing=gate.BuildApprovalScope("verified-device",7,names,"storage:throw"); assert(throwing.ok());
 throwing.value().expires_at_monotonic_seconds=20;
 auto registration=registry.RegisterApproval("grant-throw",throwing.value(),"trusted-evidence-3");
 assert(!registration.ok()&&registration.error().code==core::ErrorCode::kInternalError);
 presence.throw_on_verify=false;
 assert(registry.RegisterApproval("grant-throw",throwing.value(),"trusted-evidence-3-retry").ok());
 auto pending_scope=gate.BuildApprovalScope("verified-device",7,names,"storage:pending"); assert(pending_scope.ok());
 pending_scope.value().expires_at_monotonic_seconds=20;
 presence.block=true; presence.entered=false; presence.release=false;
 std::atomic<bool> first_registered{false};
 std::thread registering([&] { auto result=registry.RegisterApproval("grant-pending",pending_scope.value(),"evidence-pending"); first_registered.store(result.ok()); });
 { std::unique_lock<std::mutex> lock(presence.block_mutex); presence.block_cv.wait(lock,[&]{return presence.entered;}); }
 const int calls_while_pending=presence.calls.load();
 auto duplicate_pending=registry.RegisterApproval("grant-pending",pending_scope.value(),"evidence-duplicate");
 assert(!duplicate_pending.ok());
 assert(presence.calls.load()==calls_while_pending);
 { std::lock_guard<std::mutex> lock(presence.block_mutex); presence.release=true; presence.block=false; }
 presence.block_cv.notify_all(); registering.join(); assert(first_registered.load());

 auto revoked_pending_scope=gate.BuildApprovalScope("verified-device",7,names,"storage:pending-revoked"); assert(revoked_pending_scope.ok());
 revoked_pending_scope.value().expires_at_monotonic_seconds=20;
 presence.block=true; presence.entered=false; presence.release=false;
 std::atomic<bool> revoked_pending_registered{true};
 std::thread revoked_registering([&] {
  auto result=registry.RegisterApproval("grant-pending-revoked",revoked_pending_scope.value(),"evidence-pending-revoked");
  revoked_pending_registered.store(result.ok());
 });
 { std::unique_lock<std::mutex> lock(presence.block_mutex); presence.block_cv.wait(lock,[&]{return presence.entered;}); }
 assert(registry.Revoke("grant-pending-revoked"));
 { std::lock_guard<std::mutex> lock(presence.block_mutex); presence.release=true; presence.block=false; }
 presence.block_cv.notify_all(); revoked_registering.join();
 assert(!revoked_pending_registered.load());
 assert(!registry.RegisterApproval("grant-pending-revoked",revoked_pending_scope.value(),"evidence-pending-revoked-reuse").ok());

 auto racing=gate.BuildApprovalScope("verified-device",7,names,"storage:race"); assert(racing.ok());
 racing.value().expires_at_monotonic_seconds=20;
 assert(registry.RegisterApproval("grant-race",racing.value(),"trusted-evidence-race").ok());
 std::atomic<int> accepted{0};
 auto consume=[&] {
  auto result=gate.ConsumeCreateApproval("grant-race","verified-device",7,names,"storage:race");
  if(result.ok()&&result.value()) ++accepted;
 };
 std::thread first(consume); std::thread second(consume);
 first.join(); second.join();
 assert(accepted.load()==1);
 clock.throw_on_read=true;
 auto clock_failure=registry.ConsumeApproval("grant-1",scope.value());
 assert(!clock_failure.ok()&&clock_failure.error().code==core::ErrorCode::kInternalError);
 return 0;
}