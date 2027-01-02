// Track 5: Storage & Mount Identity Security Auditor.
// Directly audits IsValidStorageMountIdentity, RegisteredStorageDirectoryProvider,
// and PosixReadOnlyStorageProvider against partial/spoofed mount identities,
// stale mount generations, symlink exposure, forged tokens, and mutation bypasses.

#include "adamz/storage/posix_read_only_storage_provider.h"
#include "adamz/storage/registered_storage_directory_provider.h"
#include "adamz_audit/audit_report.h"
#include "adamz_audit/fault_injection.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using adamz::core::Error;
using adamz::core::ErrorCode;
using adamz::core::Result;
using adamz::storage::IStorageMountIdentityVerifier;
using adamz::storage::IStorageOpaqueTokenProvider;
using adamz::storage::IsValidStorageMountIdentity;
using adamz::storage::PosixReadOnlyStorageProvider;
using adamz::storage::RegisteredStorageDirectoryProvider;
using adamz::storage::StorageLocation;
using adamz::storage::StorageMountIdentity;
using namespace adamz_audit;

namespace {

class StubIdentityVerifier final : public IStorageMountIdentityVerifier {
public:
    enum class Mode { kAllow, kDeny, kError, kThrow };
    Result<bool> Verify(int, const StorageMountIdentity&) const override {
        if (mode == Mode::kThrow) throw std::runtime_error("identity verifier fault");
        if (mode == Mode::kError) {
            return Result<bool>::Failure(Error{ErrorCode::kIoFailure, "verify failed", "", false, false});
        }
        return Result<bool>::Success(mode == Mode::kAllow);
    }
    Mode mode{Mode::kAllow};
};

class SeqTokenProvider final : public IStorageOpaqueTokenProvider {
public:
    Result<std::string> GenerateToken() override {
        return Result<std::string>::Success("stktoken" + std::to_string(100000 + ++counter));
    }
    int counter{0};
};

}  // namespace

int main(int argc, char** argv) {
    std::string json_out = argc > 1 ? argv[1] : "storage_mount_identity_audit_findings.json";
    FindingCollector collector("storage_mount_identity_auditor");
    ScopedTempDir sandbox("adamz-stor-audit-");

    // 1. All-or-nothing StorageMountIdentity validation.
    {
        const StorageMountIdentity empty{};
        const StorageMountIdentity valid{"fs-uuid-1234", 10, 20, true};
        const StorageMountIdentity missing_uuid{"", 10, 20, true};
        const StorageMountIdentity missing_dev{"fs-uuid-1234", 0, 20, true};
        const StorageMountIdentity missing_ino{"fs-uuid-1234", 10, 0, true};
        const StorageMountIdentity unstable_with_fields{"fs-uuid-1234", 10, 20, false};
        const StorageMountIdentity oversized_uuid{std::string(257, 'x'), 10, 20, true};

        const bool ok =
            IsValidStorageMountIdentity(empty) &&
            IsValidStorageMountIdentity(valid) &&
            !IsValidStorageMountIdentity(missing_uuid) &&
            !IsValidStorageMountIdentity(missing_dev) &&
            !IsValidStorageMountIdentity(missing_ino) &&
            !IsValidStorageMountIdentity(unstable_with_fields) &&
            !IsValidStorageMountIdentity(oversized_uuid);
        collector.Check(
            ok, "STOR-ID-001", "critical",
            "platform/adamz/storage/include/adamz/storage/posix_read_only_storage_provider.h",
            "IsValidStorageMountIdentity",
            "All-or-nothing mount identity check accepts empty/complete identities and rejects partial, unstable, or oversized ones.",
            "Test empty, complete, missing UUID/dev/ino, stable=false with fields, and 257-byte UUID.",
            "Never infer persistent filesystem identity from process-local mount_generation alone.",
            "storage_mount_identity_auditor:STOR-ID-001");
    }

    // 2. RegisteredStorageDirectoryProvider generation pinning, verifier fail-closed, Quiesce & Unregister.
    {
        const int root_fd = sandbox.MakeSubDir("reg_root", 0700);
        const int outside_fd = sandbox.MakeSubDir("reg_outside", 0700);
        WriteTextFileAt(root_fd, "safe.txt", "hello-storage", 0600);
        WriteTextFileAt(outside_fd, "secret.txt", "CANARY", 0600);
        (void)symlinkat(sandbox.Join("reg_outside/secret.txt").c_str(), root_fd, "evil_link");
        close(outside_fd);

        struct stat st{};
        const bool stat_ok = fstat(root_fd, &st) == 0;
        const StorageMountIdentity id{
            "fs-uuid-audit", static_cast<std::uint64_t>(st.st_dev),
            static_cast<std::uint64_t>(st.st_ino), true};
        const StorageLocation loc{"audit-ro", "slot-1"};

        StubIdentityVerifier verifier;
        RegisteredStorageDirectoryProvider reg(&verifier);

        const bool unreg_denied = !reg.OpenLocationDirectory(loc).ok();
        const bool zero_gen_denied = !reg.Register(loc, root_fd, 0, id).ok();

        // Verifier fail-closed on deny/error/throw during Register().
        verifier.mode = StubIdentityVerifier::Mode::kDeny;
        const bool deny_ok = !reg.Register(loc, root_fd, 10, id).ok();
        verifier.mode = StubIdentityVerifier::Mode::kError;
        const bool err_ok = !reg.Register(loc, root_fd, 10, id).ok();
        verifier.mode = StubIdentityVerifier::Mode::kThrow;
        const bool throw_ok = !reg.Register(loc, root_fd, 10, id).ok();
        verifier.mode = StubIdentityVerifier::Mode::kAllow;

        const bool reg_ok = stat_ok && reg.Register(loc, root_fd, 10, id).ok();
        const bool dup_reg_denied = !reg.Register(loc, root_fd, 10, id).ok() &&
                                    !reg.Register(loc, root_fd, 9, id).ok();

        bool open_ok = false;
        {
            auto open_res = reg.OpenLocationDirectory(loc);
            open_ok = open_res.ok() && open_res.value().mount_generation == 10;
            if (open_res.ok() && open_res.value().fd >= 0) close(open_res.value().fd);
        }

        collector.Check(
            unreg_denied && zero_gen_denied && reg_ok && dup_reg_denied &&
                deny_ok && err_ok && throw_ok && open_ok,
            "STOR-REG-001", "critical",
            "platform/adamz/storage/src/registered_storage_directory_provider.cpp",
            "RegisteredStorageDirectoryProvider",
            "Directory registry enforces nonzero monotonic mount generations and fails closed on verifier deny/error/throw during registration.",
            "Open unregistered loc, register gen=0, register under kDeny/kError/kThrow verifier modes, then verify duplicate/stale Register() fails.",
            "Keep verifier checked before retaining any persistent mount identity and enforce strictly increasing mount generations.",
            "storage_mount_identity_auditor:STOR-REG-001");

        // 3. PosixReadOnlyStorageProvider: symlink exclusion, stale generation, forged token, Copy/Delete denied.
        SeqTokenProvider tokens;
        PosixReadOnlyStorageProvider ro("audit-ro", reg, tokens);
        auto page = ro.List(loc);
        bool saw_safe = false, saw_symlink = false;
        std::string safe_id;
        if (page.ok()) {
            for (const auto& entry : page.value().entries) {
                if (entry.display_name == "safe.txt") { saw_safe = true; safe_id = entry.opaque_entry_id; }
                if (entry.display_name == "evil_link") { saw_symlink = true; }
            }
        }
        const bool read_ok = !safe_id.empty() && ro.Read(loc, safe_id, 0, 64).ok();
        const bool forged_denied = !ro.Read(loc, "forged-token-999", 0, 64).ok();
        const bool wrong_loc_denied = !ro.Read(StorageLocation{"audit-ro", "other"}, safe_id, 0, 64).ok();
        const bool copy_denied = !ro.Copy(loc, safe_id, loc, "copy.txt", "valid-looking-auth").ok();
        const bool delete_denied = !ro.Delete(loc, safe_id, "valid-looking-auth").ok();

        // Quiesce blocks new opens; Unregister + stale/equal gen rejected; newer gen invalidates old token!
        const bool quiesced = reg.Quiesce(loc, 10);
        const bool open_quiesced_denied = quiesced && !reg.OpenLocationDirectory(loc).ok();
        const bool unreg_ok = reg.Unregister(loc);
        const bool replay_gen_denied = unreg_ok && !reg.Register(loc, root_fd, 10, id).ok();
        const bool rereg_ok = replay_gen_denied && reg.Register(loc, root_fd, 11, id).ok();
        const bool stale_token_denied = rereg_ok && !ro.Read(loc, safe_id, 0, 64).ok();
        const bool final_unreg_ok = reg.Unregister(loc);
        const bool after_unreg_denied = final_unreg_ok && !reg.OpenLocationDirectory(loc).ok();
        close(root_fd);

        collector.Check(
            page.ok() && saw_safe && !saw_symlink && read_ok && forged_denied &&
                wrong_loc_denied && copy_denied && delete_denied &&
                open_quiesced_denied && stale_token_denied && after_unreg_denied,
            "STOR-RO-001", "critical",
            "platform/adamz/storage/src/posix_read_only_storage_provider.cpp",
            "PosixReadOnlyStorageProvider",
            "Read-only provider hides symlinks, rejects forged/wrong-location/stale-generation tokens, and denies Copy/Delete even with auth token.",
            "List dir containing safe.txt + evil_link, read valid/forged/wrong-loc, attempt Copy/Delete, bump mount_generation, re-read old token.",
            "Keep opaque token binding to (location_id, mount_generation, dev, ino) and fail closed on mutations.",
            "storage_mount_identity_auditor:STOR-RO-001");
    }

    collector.PrintSummary();
    if (!collector.WriteJson(json_out)) {
        std::cerr << "ERROR: failed to write " << json_out << "\n";
        return 2;
    }
    return collector.confirmed_critical() > 0 ? 1 : 0;
}
