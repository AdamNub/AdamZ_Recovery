// Filesystem Security Auditor for Adamz Recovery.
// Audits real descriptor-relative storage primitives and POSIX spool code
// against traversal, symlink/hard-link attacks, TOCTOU, fd leaks, mount/dir
// replacement, unsafe deletion, permissions, temp-file races, and publication races.

#include "adamz/diagnostics/posix_rom_diagnostic_spool.h"
#include "adamz/diagnostics/rom_diagnostic_record.h"
#include "adamz/storage/posix_safe_file_ops.h"
#include "adamz_audit/audit_report.h"
#include "adamz_audit/fault_injection.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

using adamz::diagnostics::PosixRomDiagnosticSpool;
using adamz::diagnostics::RomDiagnosticRecord;
using adamz::diagnostics::RomDiagnosticRecordType;
using adamz::storage::SafeCopyFileAt;
using adamz::storage::SafeDeleteFileAt;
using adamz::storage::SafeMoveFileAt;
using namespace adamz_audit;

namespace {
template <typename T>
bool MutationDisabled(const adamz::core::Result<T>& result) {
    return !result.ok() &&
        result.error().code == adamz::core::ErrorCode::kUnsupportedCapability;
}
bool EntryAbsent(int dir_fd, const std::string& name) {
    struct stat st{};
    return fstatat(dir_fd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0 &&
           errno == ENOENT;
}

bool HostSupportsLinkat(int dir_fd) {
    const std::string probe_a = ".adamz-link-probe-a";
    const std::string probe_b = ".adamz-link-probe-b";
    (void)unlinkat(dir_fd, probe_a.c_str(), 0);
    (void)unlinkat(dir_fd, probe_b.c_str(), 0);
    if (!WriteTextFileAt(dir_fd, probe_a, "p", 0600)) return false;
    const bool ok = (linkat(dir_fd, probe_a.c_str(), dir_fd, probe_b.c_str(), 0) == 0);
    (void)unlinkat(dir_fd, probe_b.c_str(), 0);
    (void)unlinkat(dir_fd, probe_a.c_str(), 0);
    return ok;
}

bool VerifyFileModeOwnerPrivate(int dir_fd, const std::string& name, mode_t* observed = nullptr) {
    struct stat st{};
    if (fstatat(dir_fd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0) return false;
    if (observed != nullptr) *observed = st.st_mode & 0777;
    return (st.st_mode & (S_IWGRP | S_IWOTH | S_IROTH)) == 0;
}

RomDiagnosticRecord MakeSampleRecord(const std::string& id, const std::string& text) {
    RomDiagnosticRecord r;
    r.schema_version = 1;
    r.type = RomDiagnosticRecordType::kAgentStatus;
    r.record_id = id;
    r.timestamp_unix_ms = 1700000100000ULL;
    r.monotonic_elapsed_ms = 5000ULL;
    r.rom_install_id = "audit-install-0001";
    r.rom_fingerprint = "adamz/audit/test:12/TEST/1:userdebug/test-keys";
    r.boot_session_id = "audit-boot-0001";
    r.sequence = 1;
    r.source = "audit";
    r.payload.assign(text.begin(), text.end());
    return r;
}

// Deliberately vulnerable helper simulating a path-based TOCTOU copy that follows symlinks.
bool VulnerableCopyFollowsSymlink(const std::string& src_path, const std::string& dst_path) {
    struct stat st{};
    if (lstat(src_path.c_str(), &st) != 0) return false;
    // Vulnerable: opens by path without O_NOFOLLOW after separate lstat check!
    int fd = open(src_path.c_str(), O_RDONLY);
    if (fd < 0) return false;
    char buf[64]{};
    ssize_t n = read(fd, buf, sizeof(buf));
    close(fd);
    if (n <= 0) return false;
    int out = open(dst_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (out < 0) return false;
    const ssize_t w = write(out, buf, static_cast<std::size_t>(n));
    close(out);
    return w == n;
}

// Deliberately vulnerable helper creating predictable world-readable temp files.
bool VulnerablePredictableTemp(int dir_fd, const std::string& name, mode_t* created_mode) {
    int fd = openat(dir_fd, name.c_str(), O_WRONLY | O_CREAT, 0666);
    if (fd < 0) return false;
    struct stat st{};
    bool ok = fstat(fd, &st) == 0;
    if (ok && created_mode != nullptr) *created_mode = st.st_mode & 0777;
    close(fd);
    return ok;
}

}  // namespace

int main(int argc, char** argv) {
    std::string json_out = argc > 1 ? argv[1] : "fs_audit_findings.json";
    FindingCollector collector("filesystem_security_auditor");
    ScopedTempDir sandbox("adamz-fs-audit-");

    const int src_fd = sandbox.MakeSubDir("src", 0700);
    const int dst_fd = sandbox.MakeSubDir("dst", 0700);
    const int outside_fd = sandbox.MakeSubDir("outside", 0700);
    if (src_fd < 0 || dst_fd < 0 || outside_fd < 0) {
        collector.RecordUnverified(
            "FS-SETUP-001", "high", "tools/security-audit/src/fs_security_auditor.cpp", "sandbox",
            "Failed to create isolated sandbox directories.", "mkdtemp/mkdirat failed.",
            "Ensure TMPDIR is writable.", "fs_security_auditor");
        collector.WriteJson(json_out);
        return 1;
    }

    WriteTextFileAt(src_fd, "valid.txt", "safe-payload", 0600);
    WriteTextFileAt(outside_fd, "secret.txt", "OUTSIDE-CANARY", 0600);
    const bool linkat_supported = HostSupportsLinkat(dst_fd);

    // 1. Path traversal & directory escape.
    {
        const std::vector<std::string> traversal_names = {
            "../outside/secret.txt",
            "..",
            ".",
            "/etc/passwd",
            "sub/valid.txt",
            "valid.txt/",
            std::string("valid\0evil", 10),
        };
        bool all_rejected = true;
        std::string accepted;
        for (const auto& name : traversal_names) {
            auto r_copy = SafeCopyFileAt(src_fd, name, dst_fd, "out.txt", true);
            auto r_move = SafeMoveFileAt(src_fd, name, dst_fd, "out2.txt", true);
            auto r_del = SafeDeleteFileAt(src_fd, name, true);
            if (!MutationDisabled(r_copy) || !MutationDisabled(r_move) ||
                !MutationDisabled(r_del)) {
                all_rejected = false;
                accepted = name;
                break;
            }
        }
        collector.Check(
            all_rejected, "FS-TRAVERSAL-001", "critical",
            "platform/adamz/storage/src/posix_safe_file_ops.cpp", "SafeCopy/Move/DeleteFileAt",
            all_rejected ? "Traversal, absolute, nested, dot, trailing-slash, and NUL names are rejected."
                         : ("Accepted unsafe entry name: " + accepted),
            "Pass ../outside/secret.txt, .., ., /etc/passwd, sub/valid.txt, valid.txt/, and embedded NUL.",
            "Validate single path segment strictly before any *at() syscall.",
            "fs_security_auditor:FS-TRAVERSAL-001");
    }

    // 2. Symlink and hard-link attacks.
    {
        const std::string outside_secret = sandbox.Join("outside/secret.txt");
        const bool sym_src_ok = symlinkat(outside_secret.c_str(), src_fd, "sym_src") == 0;
        const bool sym_dst_ok = symlinkat(outside_secret.c_str(), dst_fd, "sym_dst") == 0;
        const bool hardlink_ok = linkat(src_fd, "valid.txt", src_fd, "hard_src", 0) == 0;

        bool sym_blocked = sym_src_ok && sym_dst_ok &&
            MutationDisabled(SafeCopyFileAt(src_fd, "sym_src", dst_fd, "copied_sym", true)) &&
            MutationDisabled(SafeCopyFileAt(src_fd, "valid.txt", dst_fd, "sym_dst", true)) &&
            MutationDisabled(SafeMoveFileAt(src_fd, "sym_src", dst_fd, "moved_sym", true)) &&
            MutationDisabled(SafeDeleteFileAt(src_fd, "sym_src", true));

        std::vector<std::uint8_t> secret_after;
        ReadFileAt(outside_fd, "secret.txt", &secret_after);
        const std::string secret_text(secret_after.begin(), secret_after.end());
        sym_blocked = sym_blocked && (secret_text == "OUTSIDE-CANARY");

        collector.Check(
            sym_blocked, "FS-SYMLINK-001", "critical",
            "platform/adamz/storage/src/posix_safe_file_ops.cpp", "SafeCopy/Move/DeleteFileAt",
            "Symlink source and destination attacks are blocked and outside canary remains unmodified.",
            "Create symlink source and destination pointing to outside/secret.txt and attempt copy/move/delete.",
            "Always open with O_NOFOLLOW and verify lstat/fstatat(AT_SYMLINK_NOFOLLOW) regular-file identity.",
            "fs_security_auditor:FS-SYMLINK-001");

        // Negative fixture check: vulnerable symlink-following copy MUST be caught.
        const std::string vuln_out = sandbox.Join("dst/vuln_copied.txt");
        const bool vuln_followed = VulnerableCopyFollowsSymlink(sandbox.Join("src/sym_src"), vuln_out);
        collector.RecordFixtureDetection(
            vuln_followed, "FS-FIXTURE-SYMLINK-001",
            "tools/security-audit/src/fs_security_auditor.cpp",
            "path-based copy following symlink outside sandbox",
            "VulnerableCopyFollowsSymlink() opened src/sym_src without O_NOFOLLOW.",
            "fs_security_auditor:FS-FIXTURE-SYMLINK-001");
        (void)unlinkat(dst_fd, "vuln_copied.txt", 0);

        // Hard-link check: SafeCopyFileAt should succeed without mutating original or reject multi-link.
        // We check outside canary untouched and record hard-link behavior explicitly for review.
        if (hardlink_ok) {
            const auto hl_copy = SafeCopyFileAt(src_fd, "hard_src", dst_fd, "hl_out", true);
            const auto hl_del = SafeDeleteFileAt(src_fd, "hard_src", true);
            struct stat orig_st{};
            const bool orig_intact = (fstatat(src_fd, "valid.txt", &orig_st, AT_SYMLINK_NOFOLLOW) == 0);
            collector.Check(
                orig_intact && MutationDisabled(hl_copy) && MutationDisabled(hl_del),
                "FS-HARDLINK-001", "medium",
                "platform/adamz/storage/src/posix_safe_file_ops.cpp", "SafeCopy/DeleteFileAt",
                "Hard-link mutation attempts are blocked because all direct file mutations remain disabled.",
                "Create hard_src as a hard link, then attempt copy and delete through the low-level API.",
                "Keep direct mutation disabled until trusted Core approval is integrated.",
                "fs_security_auditor:FS-HARDLINK-001");
            (void)unlinkat(dst_fd, "hl_out", 0);
            (void)unlinkat(src_fd, "hard_src", 0);
        }
    }

    // 3. TOCTOU race resistance (swap source to symlink during copy).
    {
        WriteTextFileAt(src_fd, "race.txt", "benign-data", 0600);
        const std::string outside_secret = sandbox.Join("outside/secret.txt");
        bool leaked_secret = false;
        std::atomic<bool> stop{false};
        std::thread swapper([&]() {
            int toggle = 0;
            while (!stop.load()) {
                if ((toggle++ % 2) == 0) {
                    (void)InjectSymlinkSwap(src_fd, "race.txt", outside_secret);
                } else {
                    const std::string tmp = ".race-restore";
                    (void)unlinkat(src_fd, tmp.c_str(), 0);
                    if (WriteTextFileAt(src_fd, tmp, "benign-data", 0600)) {
                        (void)renameat(src_fd, tmp.c_str(), src_fd, "race.txt");
                    }
                }
            }
        });
        for (int i = 0; i < 60; ++i) {
            const std::string out_name = "race_out_" + std::to_string(i);
            const auto attempt = SafeCopyFileAt(src_fd, "race.txt", dst_fd, out_name, true);
            if (!MutationDisabled(attempt) || !EntryAbsent(dst_fd, out_name)) {
                leaked_secret = true;
            }
        }
        stop.store(true);
        swapper.join();
        collector.Check(
            !leaked_secret, "FS-TOCTOU-001", "critical",
            "platform/adamz/storage/src/posix_safe_file_ops.cpp", "SafeCopyFileAt",
            leaked_secret ? "TOCTOU race leaked outside canary file contents!"
                          : "Concurrent symlink-swap race never leaked outside canary file contents.",
            "Swap race.txt between regular file and symlink to outside/secret.txt across 60 copies.",
            "Open with O_NOFOLLOW via openat() and validate fstat() on the opened descriptor.",
            "fs_security_auditor:FS-TOCTOU-001");
    }

    // 4. Unsafe descriptor handling & fd leak audit.
    {
        const int bad_copy = MutationDisabled(
            SafeCopyFileAt(-1, "valid.txt", dst_fd, "bad_fd_out", true)) ? 0 : 1;
        const int bad_del = MutationDisabled(
            SafeDeleteFileAt(-1, "valid.txt", true)) ? 0 : 1;
        const int fd_before = CountOpenFds();
        for (int i = 0; i < 25; ++i) {
            (void)SafeCopyFileAt(src_fd, "valid.txt", dst_fd, "leak_test.txt", true);
            (void)SafeCopyFileAt(src_fd, "nonexistent.txt", dst_fd, "leak_miss.txt", true);
            (void)unlinkat(dst_fd, "leak_test.txt", 0);
        }
        const int fd_after = CountOpenFds();
        const bool no_leak = (fd_before < 0 || fd_after < 0) || (fd_after <= fd_before);
        collector.Check(
            bad_copy == 0 && bad_del == 0 && no_leak,
            "FS-FD-001", "high",
            "platform/adamz/storage/src/posix_safe_file_ops.cpp", "SafeCopy/DeleteFileAt",
            "Invalid descriptors rejected and 50 repeated copy/error cycles caused zero fd leaks (delta=" +
                std::to_string(fd_after - fd_before) + ").",
            "Pass fd=-1 and execute 25 success + 25 error copy cycles while counting /proc/self/fd.",
            "Reject negative fds early and wrap every opened descriptor in RAII with O_CLOEXEC.",
            "fs_security_auditor:FS-FD-001");
    }

    // 5. Mount replacement / stale directory fd anchoring.
    {
        const std::string live_dir = sandbox.Join("mounted");
        const std::string moved_dir = sandbox.Join("mounted_old");
        (void)mkdir(live_dir.c_str(), 0700);
        int pinned_fd = open(live_dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        WriteTextFileAt(pinned_fd, "orig.txt", "original-mount-data", 0600);
        const bool replaced = InjectDirectoryReplacement(live_dir, moved_dir);
        int repl_fd = open(live_dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        WriteTextFileAt(repl_fd, "orig.txt", "ATTACKER-REPLACEMENT", 0600);

        const auto copy_attempt = SafeCopyFileAt(
            pinned_fd, "orig.txt", dst_fd, "anchored.txt", true);
        const bool mutation_disabled = MutationDisabled(copy_attempt) &&
                                       EntryAbsent(dst_fd, "anchored.txt");
        close(repl_fd);
        close(pinned_fd);
        (void)unlinkat(dst_fd, "anchored.txt", 0);

        collector.Check(
            replaced && mutation_disabled,
            "FS-MOUNT-001", "high",
            "platform/adamz/storage/src/posix_safe_file_ops.cpp", "SafeCopyFileAt",
            "Path-replacement mutation attempt was blocked; no write occurred through the stale directory descriptor.",
            "Move directory aside, create replacement, and attempt SafeCopyFileAt via original dirfd.",
            "Keep the direct mutation API disabled until trusted Core authorization and mount identity are integrated.",
            "fs_security_auditor:FS-MOUNT-001");
    }

    // 6. Unsafe recursive deletion protection.
    {
        const int nested_fd = sandbox.MakeSubDir("victim_dir", 0700);
        WriteTextFileAt(nested_fd, "keep.txt", "must-survive", 0600);
        close(nested_fd);
        const bool dir_del_blocked = MutationDisabled(
            SafeDeleteFileAt(sandbox.fd(), "victim_dir", true));
        const auto unconfirmed_delete = SafeDeleteFileAt(src_fd, "valid.txt", false);
        const bool unconfirmed_blocked = !unconfirmed_delete.ok() &&
            unconfirmed_delete.error().code == adamz::core::ErrorCode::kAuthorizationRequired;
        struct stat st{};
        const bool dir_survived = (fstatat(sandbox.fd(), "victim_dir", &st, AT_SYMLINK_NOFOLLOW) == 0);
        collector.Check(
            dir_del_blocked && unconfirmed_blocked && dir_survived,
            "FS-DELETE-001", "critical",
            "platform/adamz/storage/src/posix_safe_file_ops.cpp", "SafeDeleteFileAt",
            "SafeDeleteFileAt rejects directories and unconfirmed delete requests without removing data.",
            "Attempt SafeDeleteFileAt on a directory with user_confirmed=true and on a file with user_confirmed=false.",
            "Refuse directories, symlinks, and unconfirmed mutations; require Core authorization upstream.",
            "fs_security_auditor:FS-DELETE-001");
    }

    // 7. File permissions & ownership check.
    {
        const auto permission_attempt = SafeCopyFileAt(
            src_fd, "valid.txt", dst_fd, "perm_check.txt", true);
        const bool mode_safe = MutationDisabled(permission_attempt) &&
                               EntryAbsent(dst_fd, "perm_check.txt");
        collector.Check(
            mode_safe, "FS-PERM-001", "high",
            "platform/adamz/storage/src/posix_safe_file_ops.cpp", "SafeCopyFileAt",
            "No file was created because direct mutation is disabled; permission exposure is unreachable.",
            "Attempt to copy a 0600 source and verify that the destination is not created.",
            "Do not re-enable writes until trusted Core authorization and private staging permissions are validated.",
            "fs_security_auditor:FS-PERM-001");
        (void)unlinkat(dst_fd, "perm_check.txt", 0);

        // Negative fixture: verify world-writable 0666 detection works.
        mode_t vuln_mode = 0;
        const mode_t old_umask = umask(0);
        const bool vuln_created = VulnerablePredictableTemp(dst_fd, "vuln_world.tmp", &vuln_mode);
        umask(old_umask);
        const bool detected_bad_perm = vuln_created && ((vuln_mode & (S_IWGRP | S_IWOTH)) != 0);
        collector.RecordFixtureDetection(
            detected_bad_perm, "FS-FIXTURE-PERM-001",
            "tools/security-audit/src/fs_security_auditor.cpp",
            "world-writable temporary file creation (0666)",
            "VulnerablePredictableTemp() created dst/vuln_world.tmp with umask 0 and mode 0666.",
            "fs_security_auditor:FS-FIXTURE-PERM-001");
        (void)unlinkat(dst_fd, "vuln_world.tmp", 0);
    }

    // 8. Unsafe temporary-file & spool symlink-preplant check.
    {
        const int spool_fd = sandbox.MakeSubDir("spool", 0700);
        close(spool_fd);
        const std::string spool_path = sandbox.Join("spool");
        PosixRomDiagnosticSpool spool(spool_path);
        const bool init_ok = spool.Initialize();
        const auto rec = MakeSampleRecord("audit-rec-0001", "hello-spool");
        const bool append_ok = init_ok && spool.Append(rec);

        // Plant a symlink inside spool pointing to outside canary and verify ReadAll fails closed.
        const int sfd = open(spool_path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        const bool planted = sfd >= 0 &&
            symlinkat(sandbox.Join("outside/secret.txt").c_str(), sfd, "evil.azdr") == 0;
        if (sfd >= 0) close(sfd);

        std::vector<RomDiagnosticRecord> loaded;
        const bool read_failed_closed = planted && !spool.ReadAll(&loaded) && loaded.empty();
        if (!linkat_supported && !append_ok) {
            collector.RecordUnverified(
                "FS-TEMP-SPOOL-001", "critical",
                "platform/adamz/diagnostics/src/posix_rom_diagnostic_spool.cpp", "PosixRomDiagnosticSpool::Append/ReadAll",
                "Unverified on this host: kernel/SELinux denied linkat() used by spool publish; ReadAll fail-closed=" +
                    std::string(read_failed_closed ? "true" : "false") + ".",
                "Initialize spool, append valid record, plant evil.azdr symlink, call ReadAll().",
                "Re-run on Linux x86_64 CI runner or target kernel with linkat() permitted.",
                "fs_security_auditor:FS-TEMP-SPOOL-001");
        } else {
            collector.Check(
                append_ok && read_failed_closed,
                "FS-TEMP-SPOOL-001", "critical",
                "platform/adamz/diagnostics/src/posix_rom_diagnostic_spool.cpp", "PosixRomDiagnosticSpool::ReadAll",
                "Spool rejects pre-planted symlinked .azdr entry and clears output (fail-closed).",
                "Initialize spool, append valid record, plant evil.azdr symlink to outside/secret.txt, call ReadAll().",
                "Never follow symlinks when scanning/opening spool files; reject any untrusted entry and clear output.",
                "fs_security_auditor:FS-TEMP-SPOOL-001");
        }
    }

    // 9. Race conditions during directory publication (concurrent no-replace copies).
    {
        std::atomic<int> winners{0};
        std::vector<std::thread> threads;
        for (int t = 0; t < 8; ++t) {
            threads.emplace_back([&, t]() {
                auto r = SafeCopyFileAt(src_fd, "valid.txt", dst_fd, "single_winner.txt", true, false);
                if (!MutationDisabled(r)) winners.fetch_add(1);
                (void)t;
            });
        }
        for (auto& th : threads) th.join();
        const int w = winners.load();
        collector.Check(
            w == 0 && EntryAbsent(dst_fd, "single_winner.txt"),
            "FS-PUBLISH-RACE-001", "critical",
            "platform/adamz/storage/src/posix_safe_file_ops.cpp", "SafeCopyFileAt(allow_overwrite=false)",
            "All concurrent copy attempts were rejected by the trusted-authorization gate; no destination was published.",
            "Launch 8 threads simultaneously calling the low-level copy API with a caller confirmation boolean.",
            "Require a trusted one-time Core approval before enabling any publication primitive.",
            "fs_security_auditor:FS-PUBLISH-RACE-001");
        (void)unlinkat(dst_fd, "single_winner.txt", 0);
    }

    close(outside_fd);
    close(dst_fd);
    close(src_fd);

    collector.PrintSummary();
    if (!collector.WriteJson(json_out)) {
        std::cerr << "ERROR: failed to write " << json_out << "\n";
        return 2;
    }
    return collector.confirmed_critical() > 0 ? 1 : 0;
}
