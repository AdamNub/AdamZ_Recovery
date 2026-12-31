#include "adamz/backup/authorization_backup_create_approval_gate.h"
#include <cassert>
#include <memory>
#include <string>
#include <vector>
using namespace adamz;
namespace {
class Session final : public backup::IBackupDigestSession {
public:
 core::Result<bool> Update(const std::vector<std::uint8_t>& bytes) override { size_ += bytes.size(); return core::Result<bool>::Success(true); }
 core::Result<std::string> Finish() override { return core::Result<std::string>::Success(std::string(64, static_cast<char>('a' + size_ % 6))); }
private: std::size_t size_{0};
};
class Digests final : public backup::IBackupDigestProvider {
public: core::Result<std::unique_ptr<backup::IBackupDigestSession>> CreateSha256() override {
 return core::Result<std::unique_ptr<backup::IBackupDigestSession>>::Success(std::make_unique<Session>());
} };
class Presence final : public security::ITrustedUserPresenceVerifier {
public: core::Result<bool> VerifyAndConsume(const security::ApprovalScope&, const std::string& evidence, std::uint64_t now) override {
 assert(!evidence.empty() && now == 10); return core::Result<bool>::Success(true);
} };
class Clock final : public security::ITrustedMonotonicClock { public: std::uint64_t NowSeconds() const override { return 10; } };
}
int main() {
 Presence presence; Clock clock; security::AuthorizationRegistry registry(presence, clock); Digests digests;
 backup::AuthorizationBackupCreateApprovalGate gate(registry, digests);
 const std::vector<std::string> names{"boot", "vendor_boot"};
 auto scope = gate.BuildApprovalScope("verified-device", 7, names, "storage:one"); assert(scope.ok());
 scope.value().expires_at_monotonic_seconds = 20;
 assert(registry.RegisterApproval("grant-1", scope.value(), "trusted-evidence").ok());
 assert(!gate.ConsumeCreateApproval("grant-1", "verified-device", 8, names, "storage:one").ok());
 assert(gate.ConsumeCreateApproval("grant-1", "verified-device", 7, names, "storage:one").ok());
 assert(!gate.ConsumeCreateApproval("grant-1", "verified-device", 7, names, "storage:one").ok());
 assert(!gate.BuildApprovalScope("verified-device", 7, {"boot", "boot"}, "storage:one").ok());
 return 0;
}
