// Track 6: Device Trust, Cryptography & Partition Mapping Auditor.
// Directly audits LogicalMetadataValidator, LogicalMetadataDecoder,
// PartitionSafetyGuard, and PosixProfileTrustStorePersistence against stale
// catalogs, device mismatch, overflows, corrupt LP metadata, oversized writes,
// trust-store tampering, and sequence rollback.

#include "adamz/device/logical_metadata.h"
#include "adamz/device/logical_metadata_decoder.h"
#include "adamz/device/partition_safety_guard.h"
#include "adamz/device/posix_profile_trust_store_persistence.h"
#include "adamz/security/authorization.h"
#include "adamz_audit/audit_report.h"
#include "adamz_audit/fault_injection.h"
#include "adamz_audit/sha256.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

using adamz::core::Result;
using adamz::device::ISha256Provider;
using adamz::device::LogicalExtentTarget;
using adamz::device::LogicalMetadataDecoder;
using adamz::device::LogicalMetadataModel;
using adamz::device::LogicalMetadataValidator;
using adamz::device::PartitionCatalogSnapshot;
using adamz::device::PartitionOperation;
using adamz::device::PartitionSafetyGuard;
using adamz::device::PartitionSafetyRequest;
using adamz::device::PosixProfileTrustStorePersistence;
using adamz::device::ProfileTrustStoreState;
using adamz::device::VerifiedPartitionMapping;
using adamz::recovery::DeviceIdentity;
using adamz::security::ApprovalScope;
using adamz::security::AuthorizationRegistry;
using adamz::security::ITrustedMonotonicClock;
using adamz::security::ITrustedUserPresenceVerifier;
using namespace adamz_audit;

namespace {

class AuditDeviceSha256 final : public ISha256Provider {
public:
    bool Digest(const std::uint8_t* data, std::size_t size,
                std::array<std::uint8_t, 32>* output) const override {
        if (output == nullptr || (size > 0 && data == nullptr)) return false;
        const std::vector<std::uint8_t> bytes = size > 0
            ? std::vector<std::uint8_t>(data, data + size)
            : std::vector<std::uint8_t>{};
        const std::string hex = Sha256Hex(bytes);
        if (hex.size() != 64) return false;
        for (std::size_t i = 0; i < 32; ++i) {
            auto nibble = [](char c) -> std::uint8_t {
                if (c >= '0' && c <= '9') return static_cast<std::uint8_t>(c - '0');
                return static_cast<std::uint8_t>(c - 'a' + 10);
            };
            (*output)[i] = static_cast<std::uint8_t>((nibble(hex[i * 2]) << 4) | nibble(hex[i * 2 + 1]));
        }
        return true;
    }
};

class FixedClock final : public ITrustedMonotonicClock {
public:
    std::uint64_t NowSeconds() const override { return now; }
    std::uint64_t now{1000};
};

class AcceptOnceVerifier final : public ITrustedUserPresenceVerifier {
public:
    Result<bool> VerifyAndConsume(const ApprovalScope&, const std::string&, std::uint64_t) override {
        return Result<bool>::Success(true);
    }
};

}  // namespace

int main(int argc, char** argv) {
    std::string json_out = argc > 1 ? argv[1] : "device_trust_mapping_audit_findings.json";
    FindingCollector collector("device_trust_mapping_auditor");
    ScopedTempDir sandbox("adamz-dev-audit-");

    // 1. LogicalMetadataValidator security invariants (including uint64 overflow).
    {
        PartitionCatalogSnapshot catalog;
        catalog.identity = {"Maker", "Product", "generic", "hw-audit-1", true};
        catalog.generation = 4;
        catalog.partitions = {
            {"system", 4096, "ext4", true, true, "p1"},
            {"vendor", 2048, "ext4", true, true, "p2"},
        };
        LogicalMetadataModel model;
        model.hardware_id = "hw-audit-1";
        model.catalog_generation = 4;
        model.metadata_slot = 0;
        model.geometry = {4096, 1, 512, 8192, 12288};
        model.block_devices = {{"super", 1024 * 1024, 32}};
        model.groups = {{"default", 16384}};
        model.partitions = {
            {"system", "default", 0, {{0, 8, LogicalExtentTarget::kLinear, "super", 32}}},
            {"vendor", "default", 0, {{0, 4, LogicalExtentTarget::kLinear, "super", 40}}},
        };
        model.source_evidence_reference = "liblp:audit:1";

        LogicalMetadataValidator validator;
        const bool baseline_ok = validator.Validate(catalog, model).ok();
        auto stale = model; stale.catalog_generation++;
        auto wrong_hw = model; wrong_hw.hardware_id = "other-hw";
        auto bad_slot = model; bad_slot.metadata_slot = 2;
        auto overlap = model; overlap.partitions[1].extents[0].physical_sector = 34;
        auto oob = model; oob.partitions[0].extents[0].physical_sector = 999999;
        auto uncat = model; uncat.partitions.push_back({"product", "default", 0, {{0, 1, LogicalExtentTarget::kLinear, "super", 44}}});
        auto overflow = model; overflow.geometry.metadata_max_size = 0xFFFFFFFFFFFFFFFFULL; overflow.geometry.slot_count = 4;

        collector.Check(
            baseline_ok &&
                !validator.Validate(catalog, stale).ok() &&
                !validator.Validate(catalog, wrong_hw).ok() &&
                !validator.Validate(catalog, bad_slot).ok() &&
                !validator.Validate(catalog, overlap).ok() &&
                !validator.Validate(catalog, oob).ok() &&
                !validator.Validate(catalog, uncat).ok() &&
                !validator.Validate(catalog, overflow).ok(),
            "DEV-META-001", "critical",
            "platform/adamz/device-framework/src/logical_metadata.cpp", "LogicalMetadataValidator",
            "Logical metadata validator rejects stale gen, wrong hardware ID, bad slot, overlapping/OOB extents, uncatalogued partition, and uint64 overflow.",
            "Mutate each security invariant of a valid LogicalMetadataModel and verify Validate() fails closed.",
            "Keep full bounds, overlap, alignment, and overflow checks before accepting any dynamic partition layout.",
            "device_trust_mapping_auditor:DEV-META-001");
    }

    // 2. LogicalMetadataDecoder malformed / corrupted / empty / truncated image rejection.
    {
        LogicalMetadataDecoder decoder;
        AuditDeviceSha256 sha;
        const std::vector<std::uint8_t> empty;
        const std::vector<std::uint8_t> zeros(8192, 0);
        const std::vector<std::uint8_t> garbage = CorruptBytes(std::vector<std::uint8_t>(16384, 0xAB), CorruptionMode::kOverwriteMagic);
        const bool ok =
            !decoder.Decode(empty, "hw-1", 1, 0, "ev", sha).ok() &&
            !decoder.Decode(zeros, "hw-1", 1, 0, "ev", sha).ok() &&
            !decoder.Decode(garbage, "hw-1", 1, 0, "ev", sha).ok();
        collector.Check(
            ok, "DEV-DECODER-001", "critical",
            "platform/adamz/device-framework/src/logical_metadata_decoder.cpp", "LogicalMetadataDecoder::Decode",
            "LP metadata decoder rejects empty, zero-filled, and bad-magic super images cleanly.",
            "Pass empty, zeroed, and bad-magic buffers to Decode().",
            "Verify geometry magic, bounds, checksums, and overflow checks before parsing tables.",
            "device_trust_mapping_auditor:DEV-DECODER-001");
    }

    // 3. PartitionSafetyGuard pre-operation gate (identity, gen, size, read-only, approval).
    {
        DeviceIdentity id{"Maker", "Product", "generic", "hw-guard-1", true};
        PartitionCatalogSnapshot catalog;
        catalog.identity = id;
        catalog.generation = 9;
        catalog.partitions = {
            {"boot", 4096, "raw", false, true, "p-boot"},
            {"system_ro", 4096, "ext4", true, false, "p-ro"},
        };
        VerifiedPartitionMapping map_boot{"boot", "opaque-boot-1", 4096, 9, "map-ev-1"};
        VerifiedPartitionMapping map_ro{"system_ro", "opaque-ro-1", 4096, 9, "map-ev-2"};

        FixedClock clock;
        AcceptOnceVerifier verifier;
        AuthorizationRegistry reg(verifier, clock);
        PartitionSafetyGuard guard;

        auto make_req = [](const std::string& part, std::uint64_t bytes, const std::string& ref) {
            PartitionSafetyRequest r;
            r.caller_id = "recovery-ui";
            r.operation = PartitionOperation::kFlash;
            r.logical_name = part;
            r.parameters_fingerprint = "fp-1";
            r.approval_reference = ref;
            r.requested_bytes = bytes;
            return r;
        };

        // Unverified identity, mismatched hw, stale catalog, read-only partition, oversized write, missing approval.
        DeviceIdentity unverified = id; unverified.verified = false;
        DeviceIdentity wrong_hw = id; wrong_hw.hardware_id = "hw-other";
        VerifiedPartitionMapping stale_map = map_boot; stale_map.catalog_generation = 8;

        const bool no_approval = !guard.Authorize(catalog, id, map_boot, make_req("boot", 1024, ""), reg).ok();
        const bool unverified_denied = !guard.Authorize(catalog, unverified, map_boot, make_req("boot", 1024, "r1"), reg).ok();
        const bool wrong_hw_denied = !guard.Authorize(catalog, wrong_hw, map_boot, make_req("boot", 1024, "r2"), reg).ok();
        const bool stale_map_denied = !guard.Authorize(catalog, id, stale_map, make_req("boot", 1024, "r3"), reg).ok();
        const bool ro_denied = !guard.Authorize(catalog, id, map_ro, make_req("system_ro", 1024, "r4"), reg).ok();
        const bool oversize_denied = !guard.Authorize(catalog, id, map_boot, make_req("boot", 8192, "r5"), reg).ok();

        collector.Check(
            no_approval && unverified_denied && wrong_hw_denied && stale_map_denied && ro_denied && oversize_denied,
            "DEV-GUARD-001", "critical",
            "platform/adamz/device-framework/src/partition_safety_guard.cpp", "PartitionSafetyGuard::Authorize",
            "Partition safety guard denies missing approval, unverified/wrong identity, stale mapping, read-only partition, and oversized write.",
            "Call Authorize() violating each precondition individually.",
            "Never bypass PartitionSafetyGuard before destructive partition operations.",
            "device_trust_mapping_auditor:DEV-GUARD-001");
    }

    // 4. PosixProfileTrustStorePersistence: anti-reset, owner-private 0600 state,
    //    unsigned/stale-sequence rejection, and 1-byte tamper detection.
    {
        const int dir_fd = sandbox.MakeSubDir("trust_store", 0700);
        AuditDeviceSha256 sha;
        PosixProfileTrustStorePersistence store(dir_fd, sha);

        auto encode_azts = [&sha](const ProfileTrustStoreState& s) {
            auto put32 = [](std::vector<std::uint8_t>& b, std::uint32_t v) {
                for (int sh = 24; sh >= 0; sh -= 8) b.push_back(static_cast<std::uint8_t>(v >> sh));
            };
            auto put64 = [](std::vector<std::uint8_t>& b, std::uint64_t v) {
                for (int sh = 56; sh >= 0; sh -= 8) b.push_back(static_cast<std::uint8_t>(v >> sh));
            };
            std::vector<std::uint8_t> b = {'A', 'Z', 'T', 'S'};
            put64(b, s.sequence);
            put32(b, static_cast<std::uint32_t>(s.keys.size()));
            for (const auto& k : s.keys) {
                b.push_back(static_cast<std::uint8_t>(k.key_id.size()));
                b.insert(b.end(), k.key_id.begin(), k.key_id.end());
                b.insert(b.end(), k.ed25519_public_key.begin(), k.ed25519_public_key.end());
                b.push_back(k.revoked ? 1 : 0);
            }
            put32(b, static_cast<std::uint32_t>(s.permanently_revoked_key_ids.size()));
            for (const auto& rid : s.permanently_revoked_key_ids) {
                b.push_back(static_cast<std::uint8_t>(rid.size()));
                b.insert(b.end(), rid.begin(), rid.end());
            }
            b.insert(b.end(), s.root_signature.begin(), s.root_signature.end());
            std::array<std::uint8_t, 32> digest{};
            (void)sha.Digest(b.data(), b.size(), &digest);
            b.insert(b.end(), digest.begin(), digest.end());
            return b;
        };

        // Empty directory MUST NOT allow bootstrapping/resetting to seq=1.
        ProfileTrustStoreState s1;
        s1.sequence = 1;
        s1.keys.push_back({"key-audit-1", std::vector<std::uint8_t>(32, 0x42), false});
        s1.root_signature.assign(64, 0x5A);
        const auto empty_commit = store.Commit(0, s1);
        const bool empty_reset_blocked = !empty_commit.ok() || !empty_commit.value();

        // Seed pre-provisioned state (seq=1, mode 0600).
        const auto seed_bytes = encode_azts(s1);
        bool seeded = false;
        int seed_fd = openat(dir_fd, "profile-trust-v1.bin",
                             O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (seed_fd >= 0) {
            std::size_t off = 0;
            bool wok = true;
            while (off < seed_bytes.size()) {
                const ssize_t n = write(seed_fd, seed_bytes.data() + off, seed_bytes.size() - off);
                if (n < 0) {
                    if (errno == EINTR) continue;
                    wok = false;
                    break;
                }
                if (n == 0) { wok = false; break; }
                off += static_cast<std::size_t>(n);
            }
            seeded = wok && fsync(seed_fd) == 0;
            close(seed_fd);
        }

        auto loaded1 = store.Load();
        const bool load1_ok = seeded && loaded1.ok() && loaded1.value().sequence == 1;

        // Valid advance seq=1 -> seq=2 must succeed and preserve 0600 permissions.
        ProfileTrustStoreState s2 = s1;
        s2.sequence = 2;
        s2.keys.push_back({"key-audit-2", std::vector<std::uint8_t>(32, 0x24), false});
        s2.root_signature.assign(64, 0x6B);
        const auto c2 = store.Commit(1, s2);
        const bool commit2_ok = c2.ok() && c2.value();
        auto loaded2 = store.Load();
        const bool load2_ok = loaded2.ok() && loaded2.value().sequence == 2 &&
                              loaded2.value().keys.size() == 2;
        struct stat st{};
        const bool mode_ok = fstatat(dir_fd, "profile-trust-v1.bin", &st, AT_SYMLINK_NOFOLLOW) == 0 &&
                             (st.st_mode & 0077) == 0;

        // Stale expected_sequence=1 MUST NOT overwrite seq=2.
        ProfileTrustStoreState s3 = s2;
        s3.sequence = 3;
        const auto stale_res = store.Commit(1, s3);
        const bool stale_seq_blocked = !stale_res.ok() || !stale_res.value();

        // Missing root_signature MUST be rejected even with matching expected_sequence=2.
        ProfileTrustStoreState unsigned_s3 = s3;
        unsigned_s3.root_signature.clear();
        const bool unsigned_denied = !store.Commit(2, unsigned_s3).ok();

        // Corrupt state file -> Load() MUST fail closed.
        int tfd = openat(dir_fd, "profile-trust-v1.bin", O_RDWR | O_CLOEXEC | O_NOFOLLOW);
        bool tampered = false;
        if (tfd >= 0) {
            char byte = 0;
            if (pread(tfd, &byte, 1, 10) == 1) {
                byte ^= 0x7F;
                tampered = pwrite(tfd, &byte, 1, 10) == 1;
            }
            close(tfd);
        }
        const bool tamper_detected = tampered && !store.Load().ok();
        close(dir_fd);

        collector.Check(
            empty_reset_blocked && load1_ok && commit2_ok && load2_ok &&
                mode_ok && stale_seq_blocked && unsigned_denied && tamper_detected,
            "DEV-TRUST-001", "critical",
            "platform/adamz/device-framework/src/posix_profile_trust_store_persistence.cpp",
            "PosixProfileTrustStorePersistence",
            "Trust store blocks empty-dir reset, persists 0600 atomic updates, rejects stale/unsigned commits, and fails closed on 1-byte tamper.",
            "Test Commit(0) on empty dir, seed seq=1, commit seq=2, attempt stale expected=1 and unsigned seq=3, flip 1 byte in profile-trust-v1.bin.",
            "Keep atomic renameat, SHA-256 integrity envelope, pre-provisioned anti-reset check, and compare-and-swap sequence checks.",
            "device_trust_mapping_auditor:DEV-TRUST-001");
    }

    collector.PrintSummary();
    if (!collector.WriteJson(json_out)) {
        std::cerr << "ERROR: failed to write " << json_out << "\n";
        return 2;
    }
    return collector.confirmed_critical() > 0 ? 1 : 0;
}
