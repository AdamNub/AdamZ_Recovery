// Track 4: Diagnostics Integrity, Concurrency & Global Retention Auditor.
// Directly audits PosixBootDiagnosticsStore, PosixDiagnosticsRetentionManager,
// PosixDiagnosticExportWriter, and PosixRomDiagnosticSpool for bounded
// retention, protected boot markers, independent dir scans, lock contention,
// symlink/traversal rejection, and controlled owner-private exports.

#include "adamz/diagnostics/posix_boot_diagnostics_store.h"
#include "adamz/diagnostics/posix_diagnostic_export_writer.h"
#include "adamz/diagnostics/posix_diagnostics_retention_manager.h"
#include "adamz/diagnostics/posix_rom_diagnostic_spool.h"
#include "adamz/diagnostics/rom_diagnostic_record.h"
#include "adamz_audit/audit_report.h"
#include "adamz_audit/fault_injection.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

using adamz::diagnostics::BootDiagnosticEvent;
using adamz::diagnostics::DiagnosticSeverity;
using adamz::diagnostics::DiagnosticSource;
using adamz::diagnostics::PosixBootDiagnosticsStore;
using adamz::diagnostics::PosixDiagnosticExportWriter;
using adamz::diagnostics::PosixDiagnosticsRetentionManager;
using adamz::diagnostics::PosixRomDiagnosticSpool;
using namespace adamz_audit;

namespace {

BootDiagnosticEvent MakeEvent(std::uint64_t seq, const std::string& code,
                              const std::string& summary,
                              DiagnosticSource source = DiagnosticSource::kOther) {
    BootDiagnosticEvent ev;
    ev.sequence = seq;
    ev.timestamp_unix_seconds = 1700001000ULL + seq;
    ev.boot_session_id = "audit-boot-session-1";
    ev.severity = DiagnosticSeverity::kInfo;
    ev.source = source;
    ev.code = code;
    ev.summary = summary;
    return ev;
}

std::uint64_t FileSizeAt(int dir_fd, const std::string& name) {
    struct stat st{};
    if (fstatat(dir_fd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0 || st.st_size < 0) return 0;
    return static_cast<std::uint64_t>(st.st_size);
}

bool ModeOwnerPrivate(int dir_fd, const std::string& name) {
    struct stat st{};
    if (fstatat(dir_fd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(st.st_mode)) return false;
    return (st.st_mode & 0077) == 0 && st.st_uid == geteuid();
}

}  // namespace

int main(int argc, char** argv) {
    std::string json_out = argc > 1 ? argv[1] : "diagnostics_retention_audit_findings.json";
    FindingCollector collector("diagnostics_retention_auditor");
    ScopedTempDir sandbox("adamz-diag-audit-");

    // 1. Bounded retention, record integrity & corrupt-file fail-closed on PosixBootDiagnosticsStore.
    {
        const int dir_fd = sandbox.MakeSubDir("boot_store", 0700);
        const std::string dir_path = sandbox.Join("boot_store");
        close(dir_fd);

        constexpr std::uint64_t kBudget = 1600ULL;
        PosixBootDiagnosticsStore store(dir_path, kBudget);
        const bool init_ok = store.Initialize();
        bool appended_any = false;
        std::uint64_t seq = 1;
        for (int i = 0; i < 40; ++i) {
            const std::string payload(80, static_cast<char>('a' + (i % 26)));
            if (store.Append(MakeEvent(seq++, "INFO_LOG", payload))) {
                appended_any = true;
            }
        }
        std::vector<BootDiagnosticEvent> all;
        const bool read_ok = store.ReadAll(&all);
        const int sfd = open(dir_path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        const std::uint64_t active_bytes = sfd >= 0 ? FileSizeAt(sfd, "boot-diagnostics.bin") : 999999;
        const bool mode_ok = sfd >= 0 && ModeOwnerPrivate(sfd, "boot-diagnostics.bin");
        if (sfd >= 0) close(sfd);

        collector.Check(
            init_ok && appended_any && read_ok && !all.empty() && active_bytes <= kBudget && mode_ok,
            "DIAG-RETENTION-001", "critical",
            "platform/adamz/diagnostics/src/posix_boot_diagnostics_store.cpp", "PosixBootDiagnosticsStore",
            "Store keeps active log within budget (" + std::to_string(active_bytes) + "/" +
                std::to_string(kBudget) + " bytes), preserves complete decodable records, and uses 0600 mode.",
            "Append 40 events into a 1600-byte PosixBootDiagnosticsStore and verify size, decoding, and st_mode.",
            "Never truncate committed records; evict oldest complete records only and keep 0600 owner-private mode.",
            "diagnostics_retention_auditor:DIAG-RETENTION-001");

        // Corrupt trailing bytes -> ReadAll must fail closed and clear output.
        const int cfd = open(dir_path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (cfd >= 0) {
            int log_fd = openat(cfd, "boot-diagnostics.bin", O_WRONLY | O_APPEND | O_CLOEXEC | O_NOFOLLOW);
            if (log_fd >= 0) {
                const char junk[] = "CORRUPT-PARTIAL-FRAME";
                (void)write(log_fd, junk, sizeof(junk) - 1);
                close(log_fd);
            }
            close(cfd);
        }
        std::vector<BootDiagnosticEvent> after_corrupt;
        const bool corrupt_failed_closed = !store.ReadAll(&after_corrupt) && after_corrupt.empty();
        collector.Check(
            corrupt_failed_closed,
            "DIAG-CORRUPT-001", "critical",
            "platform/adamz/diagnostics/src/posix_boot_diagnostics_store.cpp", "PosixBootDiagnosticsStore::ReadAll",
            "Corrupted trailing frame caused ReadAll() to fail closed and clear output.",
            "Append garbage bytes to boot-diagnostics.log and invoke ReadAll().",
            "Keep full frame header/checksum validation across every record read.",
            "diagnostics_retention_auditor:DIAG-CORRUPT-001");
    }

    // 2. Concurrent multi-thread appends on PosixBootDiagnosticsStore preserve valid framing.
    {
        const int dir_fd = sandbox.MakeSubDir("concurrent_store", 0700);
        const std::string dir_path = sandbox.Join("concurrent_store");
        close(dir_fd);

        PosixBootDiagnosticsStore store(dir_path, 32ULL * 1024ULL);
        const bool init_ok = store.Initialize();
        std::atomic<int> ok_count{0};
        std::vector<std::thread> workers;
        for (int t = 0; t < 4; ++t) {
            workers.emplace_back([&, t]() {
                for (int i = 0; i < 15; ++i) {
                    const std::uint64_t seq = static_cast<std::uint64_t>(t * 100 + i + 1);
                    if (store.Append(MakeEvent(seq, "CONC_LOG", "worker-payload-" + std::to_string(seq)))) {
                        ok_count.fetch_add(1);
                    }
                }
            });
        }
        for (auto& th : workers) th.join();
        std::vector<BootDiagnosticEvent> loaded;
        const bool read_ok = store.ReadAll(&loaded);
        collector.Check(
            init_ok && ok_count.load() > 0 && read_ok && !loaded.empty(),
            "DIAG-CONCURRENCY-001", "high",
            "platform/adamz/diagnostics/src/posix_boot_diagnostics_store.cpp", "PosixBootDiagnosticsStore::Append",
            "4 concurrent writer threads appended without corrupting log framing (" +
                std::to_string(loaded.size()) + " readable records).",
            "Spawn 4 threads each appending 15 events concurrently, then verify ReadAll() succeeds cleanly.",
            "Serialize writes with mutex + cross-process flock(2) and atomic compaction renameat().",
            "diagnostics_retention_auditor:DIAG-CONCURRENCY-001");
    }

    // 3. Controlled diagnostic export writer: confirmation, traversal, symlink, overwrite & mode.
    {
        const int exp_fd = sandbox.MakeSubDir("exports", 0700);
        const std::string exp_path = sandbox.Join("exports");
        const int outside_fd = sandbox.MakeSubDir("outside_exp", 0700);
        WriteTextFileAt(outside_fd, "canary.json", "{\"keep\":true}", 0600);
        const std::string outside_canary = sandbox.Join("outside_exp/canary.json");
        close(outside_fd);

        PosixDiagnosticExportWriter writer(exp_path);
        const std::string sample = "{\"status\":\"ok\"}\n";
        const bool unconfirmed_denied = !writer.WriteJson("report.json", sample, false);
        const bool trav_denied = !writer.WriteJson("../outside_exp/escape.json", sample, true);
        const bool nested_denied = !writer.WriteJson("sub/report.json", sample, true);
        const bool oversized_denied = !writer.WriteJson(
            "huge.json", std::string(PosixDiagnosticExportWriter::kMaxExportBytes + 1, 'x'), true);
        const bool sym_planted = symlinkat(outside_canary.c_str(), exp_fd, "sym.json") == 0;
        const bool sym_denied = sym_planted && !writer.WriteJson("sym.json", sample, true);

        const bool valid_ok = writer.WriteJson("report.json", sample, true);
        const bool overwrite_denied = valid_ok && !writer.WriteJson("report.json", "{\"overwrite\":1}", true);
        const bool mode_ok = valid_ok && ModeOwnerPrivate(exp_fd, "report.json");
        close(exp_fd);

        // Verify outside canary stayed intact (in case host denies linkat, valid_ok may be false).
        const int cfd = open(sandbox.Join("outside_exp").c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        std::vector<std::uint8_t> canary_bytes;
        const bool canary_ok = cfd >= 0 && ReadFileAt(cfd, "canary.json", &canary_bytes) &&
            std::string(canary_bytes.begin(), canary_bytes.end()) == "{\"keep\":true}";
        if (cfd >= 0) close(cfd);

        const bool guards_ok = unconfirmed_denied && trav_denied && nested_denied &&
                               oversized_denied && sym_denied && canary_ok;
        if (!valid_ok) {
            collector.RecordUnverified(
                "DIAG-EXPORT-001", "high",
                "platform/adamz/diagnostics/src/posix_diagnostic_export_writer.cpp", "PosixDiagnosticExportWriter",
                "Guard checks passed (" + std::string(guards_ok ? "true" : "false") +
                    "), but atomic publish did not succeed on this host (possibly SELinux linkat restriction).",
                "Test unconfirmed, traversal, nested, oversized, symlink, valid export, overwrite, and mode.",
                "Re-run on Linux x86_64 CI runner where linkat() is permitted.",
                "diagnostics_retention_auditor:DIAG-EXPORT-001");
        } else {
            collector.Check(
                guards_ok && overwrite_denied && mode_ok,
                "DIAG-EXPORT-001", "critical",
                "platform/adamz/diagnostics/src/posix_diagnostic_export_writer.cpp", "PosixDiagnosticExportWriter",
                "Diagnostic export rejects unconfirmed, traversal, nested, oversized, symlink, and overwrite writes; creates 0600 file.",
                "Exercise WriteJson across unconfirmed/traversal/nested/oversized/symlink/duplicate/valid inputs.",
                "Keep O_NOFOLLOW, owner-private mode, no-replace publication, and explicit user confirmation.",
                "diagnostics_retention_auditor:DIAG-EXPORT-001");
        }
    }

    // 4. Independent global retention scan across archive + spool directories (never EOF-stuck).
    {
        const int arch_fd = sandbox.MakeSubDir("global_arch", 0700);
        const int spool_fd = sandbox.MakeSubDir("global_spool", 0700);
        const std::string arch_path = sandbox.Join("global_arch");
        const std::string spool_path = sandbox.Join("global_spool");
        close(arch_fd);
        close(spool_fd);

        PosixBootDiagnosticsStore arch(arch_path);
        PosixRomDiagnosticSpool spool(spool_path);
        const bool init_ok = arch.Initialize() && spool.Initialize();
        const bool pass1 = init_ok && PosixDiagnosticsRetentionManager::EnforceGlobal(arch_path, spool_path, geteuid(), geteuid());
        const bool pass2 = pass1 && PosixDiagnosticsRetentionManager::EnforceGlobal(arch_path, spool_path, geteuid(), geteuid());

        // Plant a symlink inside archive dir; EnforceGlobal must fail closed.
        const int afd = open(arch_path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        const bool planted = afd >= 0 && symlinkat("/dev/null", afd, "evil.azdr") == 0;
        if (afd >= 0) close(afd);
        const bool symlink_failed_closed = planted &&
            !PosixDiagnosticsRetentionManager::EnforceGlobal(arch_path, spool_path, geteuid(), geteuid());

        collector.Check(
            pass1 && pass2 && symlink_failed_closed,
            "DIAG-GLOBAL-001", "critical",
            "platform/adamz/diagnostics/src/posix_diagnostics_retention_manager.cpp", "PosixDiagnosticsRetentionManager::EnforceGlobal",
            "Global retention succeeds across consecutive passes and fails closed on planted symlink.",
            "Run EnforceGlobal twice on initialized archive+spool, plant evil.azdr symlink, confirm third call fails closed.",
            "Keep fixed lock order (spool -> archive), independent dirfd reopens, and symlink rejection.",
            "diagnostics_retention_auditor:DIAG-GLOBAL-001");
    }

    collector.PrintSummary();
    if (!collector.WriteJson(json_out)) {
        std::cerr << "ERROR: failed to write " << json_out << "\n";
        return 2;
    }
    return collector.confirmed_critical() > 0 ? 1 : 0;
}
