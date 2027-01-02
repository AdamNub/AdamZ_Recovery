// Authorization Security Auditor for Adamz Recovery.
// Audits real PolicyEngine, AuthorizationRegistry, AuthorizationFileRestoreApprovalGate,
// and AuthorizationBackupCreateApprovalGate against bypasses, expiry, replay,
// scope/parameter tampering, mount-generation changes, duplicates, and races.

#include "adamz/backup/authorization_backup_create_approval_gate.h"
#include "adamz/backup/authorization_file_restore_approval_gate.h"
#include "adamz/security/authorization.h"
#include "adamz/security/policy.h"
#include "adamz_audit/audit_report.h"
#include "adamz_audit/sha256.h"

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
        if (clock_to_advance != nullptr && rollback_during_verify) {
            clock_to_advance->now.store(rollback_to);
        } else if (clock_to_advance != nullptr && advance_during_verify > 0) {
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
    bool rollback_during_verify{false};
    std::uint64_t rollback_to{999};
};

using DeterministicAuditDigestProvider = adamz_audit::AuditSha256DigestProvider;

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
        clock.now.store(999);
        const bool rollback_rejected =
            !reg.ConsumeApproval("ref-live", MakeScope("p", "f", 1050)).ok();
        clock.now.store(1050);
        const bool consume_expired_rejected = !reg.ConsumeApproval("ref-live", MakeScope("p", "f", 1050)).ok();

        // Expiry elapsing mid-verification.
        clock.now.store(1000);
        verifier.clock_to_advance = &clock;
        verifier.advance_during_verify = 60;
        const bool mid_verify_expired = !reg.RegisterApproval("ref-mid", MakeScope("p", "f", 1050), "ev-4").ok();
        verifier.advance_during_verify = 0;

        // A clock moving backwards while presence verification is in flight
        // must not make the resulting grant appear newly issued.
        clock.now.store(1000);
        verifier.clock_to_advance = &clock;
        verifier.rollback_during_verify = true;
        const bool registration_rollback_rejected =
            !reg.RegisterApproval("ref-rollback-register",
                                  MakeScope("p", "f", 1100), "ev-rollback").ok();
        verifier.rollback_during_verify = false;
        clock.now.store(1000);

        collector.Check(
            reg_expired_rejected && reg_equal_now_rejected && live_ok &&
                consume_expired_rejected && rollback_rejected && mid_verify_expired &&
                registration_rollback_rejected,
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
        const auto scope = MakeScope("partition:data", "params:1", 1100);
        const bool reg1 = reg.RegisterApproval("ref-once", scope, "ev-once").ok();
        const bool dup_reg = !reg.RegisterApproval("ref-once", scope, "ev-other").ok();
        const bool consume1 = reg.ConsumeApproval("ref-once", scope).ok();
        const bool replay_consume = !reg.ConsumeApproval("ref-once", scope).ok();
        const bool rereg_after_consume = !reg.RegisterApproval("ref-once", scope, "ev-fresh").ok();
        const bool reuse_evidence = !reg.RegisterApproval("ref-second", scope, "ev-once").ok();
        const bool register_revoked = reg.RegisterApproval("ref-revoked", scope, "ev-revoked").ok();
        const bool revoke_grant = reg.Revoke("ref-revoked");
        const bool consume_revoked = !reg.ConsumeApproval("ref-revoked", scope).ok();
        const bool reregister_revoked =
            !reg.RegisterApproval("ref-revoked", scope, "ev-revoked-again").ok();

        collector.Check(
            reg1 && dup_reg && consume1 && replay_consume && rereg_after_consume &&
                reuse_evidence && register_revoked && revoke_grant &&
                consume_revoked && reregister_revoked,
            "AUTH-REPLAY-001", "critical",
            "platform/adamz/security/src/authorization.cpp", "AuthorizationRegistry",
            "Single-use approval references, duplicate registration, revoked grants, and replayed evidence are blocked.",
            "Attempt duplicate Register, replay Consume, re-register after consume/revoke, revoke a live grant, and reuse evidence.",
            "Maintain consumed/revoked tombstones and pending reference reservations under mutex.",
            "authorization_security_auditor:AUTH-REPLAY-001");
    }

    // 3. Wrong target, changed parameters, and caller mismatch.
    {
        TestClock clock;
        TestPresenceVerifier verifier;
        AuthorizationRegistry reg(verifier, clock);
        const auto scope = MakeScope("partition:userdata", "params:sha256:aaa", 1100);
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
            s.expires_at_monotonic_seconds = 1100;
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
            s.expires_at_monotonic_seconds = 1100;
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
        const auto scope = MakeScope("partition:system", "params:race", 1100);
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

        // A fresh confirmation cannot remain valid for an unbounded period.
        clock.throw_on_read.store(false);
        clock.now.store(1000);
        const bool excessive_lifetime_rejected =
            !reg.RegisterApproval("ref-long", MakeScope("p", "f", 1121), "ev-long").ok();

        collector.Check(
            mislabeled_blocked && unknown_blocked && unverified_denied &&
                preflight_denied && invalid_risk_denied &&
                verifier_throw_denied && clock_throw_denied && excessive_lifetime_rejected,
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
