#include "adamz/backup/authorization_file_restore_approval_gate.h"

#include <cassert>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <utility>

using namespace adamz;

namespace {
class DigestSession final : public backup::IBackupDigestSession {
public:
    core::Result<bool> Update(const std::vector<std::uint8_t>& bytes) override {
        for (const auto byte : bytes) {
            value_ ^= byte;
            value_ *= 1099511628211ULL;
        }
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> Finish() override {
        std::string out(64, '0');
        for (int i = 0; i < 16; ++i)
            out[63 - i] = "0123456789abcdef"[(value_ >> (i * 4)) & 15];
        return core::Result<std::string>::Success(out);
    }
private:
    std::uint64_t value_{1469598103934665603ULL};
};
class Digests final : public backup::IBackupDigestProvider {
public:
    bool throw_on_create{false};
    core::Result<std::unique_ptr<backup::IBackupDigestSession>> CreateSha256() override {
        if (throw_on_create) throw 1;
        std::unique_ptr<backup::IBackupDigestSession> session(new DigestSession());
        return core::Result<std::unique_ptr<backup::IBackupDigestSession>>::Success(
            std::move(session));
    }
};
class Presence final : public security::ITrustedUserPresenceVerifier {
public:
    bool allow{true};
    bool throw_on_verify{false};
    int calls{0};
    core::Result<bool> VerifyAndConsume(
        const security::ApprovalScope& scope, const std::string& evidence,
        std::uint64_t now) override {
        ++calls;
        if (throw_on_verify) throw 1;
        assert(scope.caller_id == "adamz.file-restore");
        assert(scope.operation_type == "file-folder-restore");
        assert(!scope.target.empty() && !scope.parameters_fingerprint.empty());
        return core::Result<bool>::Success(
            allow && evidence == "trusted-presence" && now == 100);
    }
};
class Clock final : public security::ITrustedMonotonicClock {
public:
    std::uint64_t now{100};
    std::uint64_t NowSeconds() const override { return now; }
};
}  // namespace

int main() {
    Presence presence;
    Clock clock;
    security::AuthorizationRegistry registry(presence, clock);
    Digests digests;
    backup::AuthorizationFileRestoreApprovalGate gate(registry, digests);

    const std::string backup_reference(700, 'b');
    const std::string target_reference(700, 't');
    const std::string manifest_digest(64, 'a');
    const std::vector<std::string> selection{"docs", "docs/readme.txt"};
    auto scope = gate.BuildApprovalScope(
        backup_reference, manifest_digest, target_reference, 7,
        "Restored", selection);
    assert(scope.ok());
    scope.value().expires_at_monotonic_seconds = 200;
    assert(registry.RegisterApproval("file-restore-grant", scope.value(),
                                     "trusted-presence").ok());
    auto consumed = gate.ConsumeRestoreApproval(
        "file-restore-grant", backup_reference, manifest_digest,
        target_reference, 7, "Restored", selection);
    assert(consumed.ok() && consumed.value());
    auto replay = gate.ConsumeRestoreApproval(
        "file-restore-grant", backup_reference, manifest_digest,
        target_reference, 7, "Restored", selection);
    assert(!replay.ok());

    auto changed_scope = gate.BuildApprovalScope(
        backup_reference, manifest_digest, target_reference, 7,
        "Restored", selection);
    assert(changed_scope.ok());
    changed_scope.value().expires_at_monotonic_seconds = 200;
    assert(registry.RegisterApproval("file-restore-mismatch", changed_scope.value(),
                                     "trusted-presence").ok());
    auto mismatch = gate.ConsumeRestoreApproval(
        "file-restore-mismatch", backup_reference, manifest_digest,
        target_reference, 8, "Restored", selection);
    assert(!mismatch.ok() && mismatch.error().code == core::ErrorCode::kPolicyDenied);
    auto exact_after_mismatch = gate.ConsumeRestoreApproval(
        "file-restore-mismatch", backup_reference, manifest_digest,
        target_reference, 7, "Restored", selection);
    assert(exact_after_mismatch.ok() && exact_after_mismatch.value());

    assert(!gate.BuildApprovalScope(
        std::string(1025, 'b'), manifest_digest, target_reference, 7,
        "Restored", selection).ok());
    assert(!gate.BuildApprovalScope(
        backup_reference, std::string(63, 'a'), target_reference, 7,
        "Restored", selection).ok());

    digests.throw_on_create = true;
    auto digest_failure = gate.BuildApprovalScope(
        backup_reference, manifest_digest, target_reference, 7,
        "Restored", selection);
    assert(!digest_failure.ok() &&
           digest_failure.error().code == core::ErrorCode::kInternalError);
    digests.throw_on_create = false;

    presence.throw_on_verify = true;
    auto throwing_scope = gate.BuildApprovalScope(
        backup_reference, manifest_digest, target_reference, 7,
        "Restored", selection);
    assert(throwing_scope.ok());
    throwing_scope.value().expires_at_monotonic_seconds = 200;
    auto registration = registry.RegisterApproval(
        "file-restore-throw", throwing_scope.value(), "trusted-presence");
    assert(!registration.ok() && registration.error().code == core::ErrorCode::kInternalError);
    return 0;
}
