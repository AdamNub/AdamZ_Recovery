// Authorization Security Auditor for Adamz Recovery.
// Audits real PolicyEngine, AuthorizationRegistry, AuthorizationFileRestoreApprovalGate,
// and AuthorizationBackupCreateApprovalGate against bypasses, expiry, replay,
// scope/parameter tampering, mount-generation changes, duplicates, and races.

#include "adamz/backup/authorization_backup_create_approval_gate.h"
#include "adamz/backup/authorization_file_restore_approval_gate.h"
#include "adamz/security/authorization.h"
#include "adamz/security/policy.h"
#include "adamz_audit/audit_report.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using adamz::backup::AuthorizationBackupCreateApprovalGate;
using adamz::backup::AuthorizationFileRestoreApprovalGate;
using adamz::backup::IBackupDigestProvider;
using adamz::backup::IBackupDigestSession;
using adamz::core::Error;
using adamz::core::ErrorCode;
using adamz::core::Result;
using adamz::security::ApprovalScope;
using adamz::security::AuthorizationRegistry;
using adamz::security::Decision;
using adamz::security::ITrustedMonotonicClock;
using adamz::security::ITrustedUserPresenceVerifier;
using adamz::security::PolicyEngine;
using adamz::security::PolicyRequest;
using adamz::security::RiskLevel;
using namespace adamz_audit;

namespace {

class TestClock final : public ITrustedMonotonicClock {
public:
    std::uint64_t NowSeconds() const override {
        if (throw_on_read.load()) throw std::runtime_error("clock fault");
        return now.load();
    }
    std::atomic<std::uint64_t> now{1000};
    std::atomic<bool> throw_on_read{false};
};

class TestPresenceVerifier final : public ITrustedUserPresenceVerifier {
public:
    Result<bool> VerifyAndConsume(const ApprovalScope&, const std::string& evidence_ref,
                                  std::uint64_t) override {
        if (clock_to_advance != nullptr && advance_during_verify > 0) {
            clock_to_advance->now.fetch_add(advance_during_verify);
        }
        if (throw_on_verify) throw std::runtime_error("verifier fault");
        if (reject_all) {
            return Result<bool>::Failure(Error{ErrorCode::kPolicyDenied, "rejected", "", false, false});
        }
        if (used_evidence.count(evidence_ref) != 0) {
            return Result<bool>::Failure(Error{ErrorCode::kAuthorizationRequired, "replayed evidence", "", false, false});
        }
        used_evidence.insert(evidence_ref);
        return Result<bool>::Success(true);
    }
    std::set<std::string> used_evidence;
    bool reject_all{false};
    bool throw_on_verify{false};
    TestClock* clock_to_advance{nullptr};
    std::uint64_t advance_during_verify{0};
};

// Minimal self-contained FIPS 180-4 SHA-256 provider so approval-gate audits
// run against real 64-char lowercase hex digests with zero external dependencies.
class Sha256DigestSession final : public IBackupDigestSession {
public:
    Result<bool> Update(const std::vector<std::uint8_t>& bytes) override {
        for (std::uint8_t b : bytes) {
            block_[block_len_++] = b;
            bit_len_ += 8;
            if (block_len_ == 64) {
                Transform(block_);
                block_len_ = 0;
            }
        }
        return Result<bool>::Success(true);
    }
    Result<std::string> Finish() override {
        block_[block_len_++] = 0x80;
        if (block_len_ > 56) {
            while (block_len_ < 64) block_[block_len_++] = 0;
            Transform(block_);
            block_len_ = 0;
        }
        while (block_len_ < 56) block_[block_len_++] = 0;
        for (int i = 7; i >= 0; --i) {
            block_[block_len_++] = static_cast<std::uint8_t>((bit_len_ >> (i * 8)) & 0xFFU);
        }
        Transform(block_);
        char hex[65];
        for (int i = 0; i < 8; ++i) {
            std::snprintf(hex + i * 8, 9, "%08x", state_[i]);
        }
        hex[64] = '\0';
        return Result<std::string>::Success(std::string(hex));
    }

private:
    static std::uint32_t Ror(std::uint32_t v, unsigned s) { return (v >> s) | (v << (32 - s)); }
    void Transform(const std::uint8_t d[64]) {
        static constexpr std::uint32_t k[64] = {
            0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
            0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
            0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
            0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
            0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
            0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
            0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
            0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2,
        };
        std::uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<std::uint32_t>(d[i * 4]) << 24) |
                   (static_cast<std::uint32_t>(d[i * 4 + 1]) << 16) |
                   (static_cast<std::uint32_t>(d[i * 4 + 2]) << 8) |
                   static_cast<std::uint32_t>(d[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const std::uint32_t s0 = Ror(w[i - 15], 7) ^ Ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = Ror(w[i - 2], 17) ^ Ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = state_[0], b = state_[1], c = state_[2], e0 = state_[3];
        std::uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
        for (int i = 0; i < 64; ++i) {
            const std::uint32_t S1 = Ror(e, 6) ^ Ror(e, 11) ^ Ror(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = h + S1 + ch + k[i] + w[i];
            const std::uint32_t S0 = Ror(a, 2) ^ Ror(a, 13) ^ Ror(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = S0 + maj;
            h = g; g = f; f = e; e = e0 + temp1;
            e0 = c; c = b; b = a; a = temp1 + temp2;
        }
        state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += e0;
        state_[4] += e; state_[5] += f; state_[6] += g; state_[7] += h;
    }

    std::uint32_t state_[8]{
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
    };
    std::uint8_t block_[64]{};
    std::size_t block_len_{0};
    std::uint64_t bit_len_{0};
};

class DeterministicAuditDigestProvider final : public IBackupDigestProvider {
public:
    Result<std::unique_ptr<IBackupDigestSession>> CreateSha256() override {
        return Result<std::unique_ptr<IBackupDigestSession>>::Success(
            std::make_unique<Sha256DigestSession>());
    }
};

// Deliberately vulnerable registry ignoring expiry, replay, and target scope.
class VulnerablePermissiveRegistry {
public:
    bool Consume(const std::string&, const ApprovalScope&) {
        return true;  // Always allows!
    }
};

ApprovalScope MakeScope(const std::string& target = "partition:system",
                        const std::string& params = "sha256:aaa",
                        std::uint64_t expires = 1100) {
    ApprovalScope s;
    s.caller_id = "recovery-ui";
    s.operation_type = "restore_files";
    s.target = target;
    s.parameters_fingerprint = params;
    s.expires_at_monotonic_seconds = expires;
    return s;
}

}  // namespace

int main(int argc, char** argv) {
    std::string json_out = argc > 1 ? argv[1] : "auth_audit_findings.json";
    FindingCollector collector("authorization_security_auditor");

    // 1. Expired approvals (already expired & expiring during presence verification).
    {
        TestClock clock;
        TestPresenceVerifier verifier;
        AuthorizationRegistry reg(verifier, clock);

        const bool reg_expired_rejected = !reg.RegisterApproval("ref-exp-1", MakeScope("p", "f", 999), "ev-1").ok();
        const bool reg_equal_now_rejected = !reg.RegisterApproval("ref-exp-2", MakeScope("p", "f", 1000), "ev-2").ok();

        const bool live_ok = reg.RegisterApproval("ref-live", MakeScope("p", "f", 1050), "ev-3").ok();
        clock.now.store(1050);
        const bool consume_expired_rejected = !reg.ConsumeApproval("ref-live", MakeScope("p", "f", 1050)).ok();

        // Expiry elapsing mid-verification.
        clock.now.store(1000);
        verifier.clock_to_advance = &clock;
        verifier.advance_during_verify = 60;
        const bool mid_verify_expired = !reg.RegisterApproval("ref-mid", MakeScope("p", "f", 1050), "ev-4").ok();
        verifier.advance_during_verify = 0;

        collector.Check(
            reg_expired_rejected && reg_equal_now_rejected && live_ok &&
                consume_expired_rejected && mid_verify_expired,
            "AUTH-EXPIRY-001", "critical",
            "platform/adamz/security/src/authorization.cpp", "AuthorizationRegistry",
            "Expired approvals rejected at registration, consumption, and when expiring mid-verification.",
            "Register with expires <= now, advance clock past expiry before Consume, and advance clock during VerifyAndConsume.",
            "Keep monotonic clock checks both before and after presence verification and on consumption.",
            "authorization_security_auditor:AUTH-EXPIRY-001");
    }

    // 2. Replayed approval references & duplicate submissions.
    {
        TestClock clock;
        TestPresenceVerifier verifier;
        AuthorizationRegistry reg(verifier, clock);
        const auto scope = MakeScope("partition:data", "params:1", 2000);
        const bool reg1 = reg.RegisterApproval("ref-once", scope, "ev-once").ok();
        const bool dup_reg = !reg.RegisterApproval("ref-once", scope, "ev-other").ok();
        const bool consume1 = reg.ConsumeApproval("ref-once", scope).ok();
        const bool replay_consume = !reg.ConsumeApproval("ref-once", scope).ok();
        const bool rereg_after_consume = !reg.RegisterApproval("ref-once", scope, "ev-fresh").ok();
        const bool reuse_evidence = !reg.RegisterApproval("ref-second", scope, "ev-once").ok();

        collector.Check(
            reg1 && dup_reg && consume1 && replay_consume && rereg_after_consume && reuse_evidence,
            "AUTH-REPLAY-001", "critical",
            "platform/adamz/security/src/authorization.cpp", "AuthorizationRegistry",
            "Single-use approval reference, duplicate registration, and replayed evidence are all blocked.",
            "Attempt double Register, double Consume, re-Register after Consume, and reused evidence reference.",
            "Maintain consumed grants and pending reference reservations under mutex.",
            "authorization_security_auditor:AUTH-REPLAY-001");
    }

    // 3. Wrong target, changed parameters, and caller mismatch.
    {
        TestClock clock;
        TestPresenceVerifier verifier;
        AuthorizationRegistry reg(verifier, clock);
        const auto scope = MakeScope("partition:userdata", "params:sha256:aaa", 2000);
        const bool ok_reg = reg.RegisterApproval("ref-scope", scope, "ev-scope").ok();

        auto wrong_target = scope;
        wrong_target.target = "partition:boot";
        auto wrong_params = scope;
        wrong_params.parameters_fingerprint = "params:sha256:bbb";
        auto wrong_caller = scope;
        wrong_caller.caller_id = "remote-adb";
        auto wrong_op = scope;
        wrong_op.operation_type = "wipe_partition";

        const bool target_blocked = !reg.ConsumeApproval("ref-scope", wrong_target).ok();
        const bool params_blocked = !reg.ConsumeApproval("ref-scope", wrong_params).ok();
        const bool caller_blocked = !reg.ConsumeApproval("ref-scope", wrong_caller).ok();
        const bool op_blocked = !reg.ConsumeApproval("ref-scope", wrong_op).ok();
        const bool exact_allowed = reg.ConsumeApproval("ref-scope", scope).ok();

        collector.Check(
            ok_reg && target_blocked && params_blocked && caller_blocked && op_blocked && exact_allowed,
            "AUTH-SCOPE-001", "critical",
            "platform/adamz/security/src/authorization.cpp", "AuthorizationRegistry::SameScope",
            "Target, parameters_fingerprint, caller_id, and operation_type mismatches are all rejected.",
            "Alter each ApprovalScope field individually and verify ConsumeApproval fails closed.",
            "Bind every approval to exact caller, operation, target, and parameter fingerprint.",
            "authorization_security_auditor:AUTH-SCOPE-001");
    }

    // 4. Mount-generation changes & parameter changes on AuthorizationFileRestoreApprovalGate.
    {
        TestClock clock;
        TestPresenceVerifier verifier;
        AuthorizationRegistry reg(verifier, clock);
        DeterministicAuditDigestProvider digests;
        AuthorizationFileRestoreApprovalGate gate(reg, digests);

        const std::vector<std::string> paths = {"DCIM/photo.jpg"};
        const std::string valid_digest(64, 'a');
        const std::string evil_digest(64, 'b');
        auto scope_res = gate.BuildApprovalScope("bkp-1", valid_digest, "target-1", 42, "restored_v1", paths);
        bool scope_ok = scope_res.ok();
        if (scope_ok) {
            auto s = scope_res.value();
            s.expires_at_monotonic_seconds = 2000;
            scope_ok = reg.RegisterApproval("ref-fr-1", s, "ev-fr-1").ok();
        }
        const bool gen_change_blocked =
            !gate.ConsumeRestoreApproval("ref-fr-1", "bkp-1", valid_digest, "target-1", 43, "restored_v1", paths).ok();
        const bool dir_change_blocked =
            !gate.ConsumeRestoreApproval("ref-fr-1", "bkp-1", valid_digest, "target-1", 42, "restored_evil", paths).ok();
        const bool path_change_blocked =
            !gate.ConsumeRestoreApproval("ref-fr-1", "bkp-1", valid_digest, "target-1", 42, "restored_v1", {"Documents/a.txt"}).ok();
        const bool digest_change_blocked =
            !gate.ConsumeRestoreApproval("ref-fr-1", "bkp-1", evil_digest, "target-1", 42, "restored_v1", paths).ok();
        const bool exact_ok =
            gate.ConsumeRestoreApproval("ref-fr-1", "bkp-1", valid_digest, "target-1", 42, "restored_v1", paths).ok();

        collector.Check(
            scope_ok && gen_change_blocked && dir_change_blocked &&
                path_change_blocked && digest_change_blocked && exact_ok,
            "AUTH-MOUNTGEN-001", "critical",
            "platform/adamz/backup/src/authorization_file_restore_approval_gate.cpp", "AuthorizationFileRestoreApprovalGate",
            "Restore gate rejects changed mount generation, directory name, selected paths, and manifest digest.",
            "Register grant for mount_generation=42 then attempt consume with 43, altered dir, altered path, altered digest.",
            "Keep mount_generation and canonical manifest digest bound inside approval fingerprint.",
            "authorization_security_auditor:AUTH-MOUNTGEN-001");
    }

    // 5. Backup create gate catalog-generation / partition-set tampering.
    {
        TestClock clock;
        TestPresenceVerifier verifier;
        AuthorizationRegistry reg(verifier, clock);
        DeterministicAuditDigestProvider digests;
        AuthorizationBackupCreateApprovalGate gate(reg, digests);
        const std::vector<std::string> parts = {"boot", "system"};
        auto scope_res = gate.BuildApprovalScope("hw-abc", 7, parts, "dest-1");
        bool reg_ok = scope_res.ok();
        if (reg_ok) {
            auto s = scope_res.value();
            s.expires_at_monotonic_seconds = 2000;
            reg_ok = reg.RegisterApproval("ref-bk-1", s, "ev-bk-1").ok();
        }
        const bool bad_gen = !gate.ConsumeCreateApproval("ref-bk-1", "hw-abc", 8, parts, "dest-1").ok();
        const bool bad_parts = !gate.ConsumeCreateApproval("ref-bk-1", "hw-abc", 7, {"boot", "userdata"}, "dest-1").ok();
        const bool exact_bk = gate.ConsumeCreateApproval("ref-bk-1", "hw-abc", 7, parts, "dest-1").ok();
        collector.Check(
            reg_ok && bad_gen && bad_parts && exact_bk,
            "AUTH-BACKUP-GATE-001", "critical",
            "platform/adamz/backup/src/authorization_backup_create_approval_gate.cpp", "AuthorizationBackupCreateApprovalGate",
            "Backup-create gate rejects tampered catalog generation and partition set.",
            "Register grant for gen=7/{boot,system}; attempt consume with gen=8 and {boot,userdata}.",
            "Require catalog_generation and exact partition list in approval fingerprint.",
            "authorization_security_auditor:AUTH-BACKUP-GATE-001");
    }

    // 6. Concurrent submissions race (16 threads competing for 1 approval).
    {
        TestClock clock;
        TestPresenceVerifier verifier;
        AuthorizationRegistry reg(verifier, clock);
        const auto scope = MakeScope("partition:system", "params:race", 2000);
        const bool reg_ok = reg.RegisterApproval("ref-race", scope, "ev-race").ok();
        std::atomic<int> successes{0};
        std::vector<std::thread> workers;
        for (int i = 0; i < 16; ++i) {
            workers.emplace_back([&]() {
                if (reg.ConsumeApproval("ref-race", scope).ok()) {
                    successes.fetch_add(1);
                }
            });
        }
        for (auto& th : workers) th.join();
        collector.Check(
            reg_ok && successes.load() == 1,
            "AUTH-RACE-001", "critical",
            "platform/adamz/security/src/authorization.cpp", "AuthorizationRegistry::ConsumeApproval",
            "16 concurrent submissions produced exactly " + std::to_string(successes.load()) + " success (expected 1).",
            "Spawn 16 threads calling ConsumeApproval() simultaneously on the same single-use reference.",
            "Hold registry mutex across existence check, expiry check, scope check, and consumed=true transition.",
            "authorization_security_auditor:AUTH-RACE-001");
    }

    // 7. UI bypass & direct native TWRP submission paths (PolicyEngine).
    {
        PolicyEngine engine;

        // Direct destructive op mislabeled as kReadOnly MUST still require approval.
        PolicyRequest mislabeled{};
        mislabeled.caller_id = "twrp-native-ui";
        mislabeled.capability = "partition.write";
        mislabeled.operation_type = "wipe_data";
        mislabeled.target = "partition:userdata";
        mislabeled.risk = RiskLevel::kReadOnly;  // attacker tries to downgrade risk
        mislabeled.device_identity_verified = true;
        mislabeled.preflight_passed = true;
        mislabeled.approval_present = false;
        const bool mislabeled_blocked = engine.Evaluate(mislabeled).decision != Decision::kAllow;

        // Unknown operation / capability MUST require approval.
        PolicyRequest unknown_op = mislabeled;
        unknown_op.operation_type = "custom_flash_magic";
        unknown_op.capability = "unknown.cap";
        const bool unknown_blocked = engine.Evaluate(unknown_op).decision != Decision::kAllow;

        // Unverified device identity MUST deny even if approval_present=true.
        PolicyRequest unverified = mislabeled;
        unverified.device_identity_verified = false;
        unverified.approval_present = true;
        unverified.approval_scope_matches = true;
        const bool unverified_denied = engine.Evaluate(unverified).decision == Decision::kDeny;

        // Failed preflight MUST deny even if approval_present=true.
        PolicyRequest bad_preflight = mislabeled;
        bad_preflight.preflight_passed = false;
        bad_preflight.approval_present = true;
        bad_preflight.approval_scope_matches = true;
        const bool preflight_denied = engine.Evaluate(bad_preflight).decision == Decision::kDeny;

        // Invalid enum risk cast MUST deny.
        PolicyRequest invalid_risk = mislabeled;
        invalid_risk.risk = static_cast<RiskLevel>(99);
        const bool invalid_risk_denied = engine.Evaluate(invalid_risk).decision == Decision::kDeny;

        // Clock failure & verifier exception MUST fail closed.
        TestClock clock;
        TestPresenceVerifier verifier;
        AuthorizationRegistry reg(verifier, clock);
        verifier.throw_on_verify = true;
        const bool verifier_throw_denied = !reg.RegisterApproval("ref-th", MakeScope(), "ev-th").ok();
        verifier.throw_on_verify = false;
        clock.throw_on_read.store(true);
        const bool clock_throw_denied = !reg.RegisterApproval("ref-ck", MakeScope(), "ev-ck").ok();

        collector.Check(
            mislabeled_blocked && unknown_blocked && unverified_denied &&
                preflight_denied && invalid_risk_denied &&
                verifier_throw_denied && clock_throw_denied,
            "AUTH-BYPASS-001", "critical",
            "platform/adamz/security/include/adamz/security/policy.h", "PolicyEngine::Evaluate",
            "UI bypass, downgraded risk, unknown op, unverified identity, failed preflight, and clock/verifier faults all fail closed.",
            "Submit downgraded RiskLevel::kReadOnly destructive request, unknown op, unverified identity, invalid risk enum, throwing clock/verifier.",
            "Never accept UI booleans or caller-supplied risk labels as substitutes for Core approval.",
            "authorization_security_auditor:AUTH-BYPASS-001");
    }

    // 8. Negative fixture check: permissive registry bypass MUST be detected.
    {
        VulnerablePermissiveRegistry bad;
        const bool bypass_accepted = bad.Consume("fake", MakeScope("wrong-target", "wrong-params", 1));
        collector.RecordFixtureDetection(
            bypass_accepted, "AUTH-FIXTURE-BYPASS-001",
            "tools/security-audit/src/authorization_security_auditor.cpp",
            "permissive authorization registry allowing forged/expired/wrong-target grants",
            "VulnerablePermissiveRegistry::Consume() returned true without validating reference, expiry, or scope.",
            "authorization_security_auditor:AUTH-FIXTURE-BYPASS-001");
    }

    collector.PrintSummary();
    if (!collector.WriteJson(json_out)) {
        std::cerr << "ERROR: failed to write " << json_out << "\n";
        return 2;
    }
    return collector.confirmed_critical() > 0 ? 1 : 0;
}
