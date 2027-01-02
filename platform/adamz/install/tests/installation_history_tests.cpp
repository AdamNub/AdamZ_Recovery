#include "adamz/install/installation_history.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace adamz;

namespace {

void Check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

const std::string kDigestA(64, 'a');
const std::string kDigestB(64, 'b');

install::InstallHistoryEntry MakeEntry(const std::string& pkg_id,
                                       std::uint64_t ts,
                                       install::InstallHistoryOutcome outcome,
                                       const std::string& summary = "ok") {
    install::InstallHistoryEntry e;
    e.timestamp_unix_seconds = ts;
    e.package_id = pkg_id;
    e.package_sha256 = kDigestA;
    e.signer_key_id = "adamz-release-1";
    e.target_slot = "b";
    e.hardware_id = "acme/device";
    e.payload_bytes = 4096;
    e.outcome = outcome;
    e.summary = summary;
    return e;
}

class FailingStore final : public install::IInstallHistoryStore {
public:
    bool fail_save{false};
    std::vector<install::InstallHistoryEntry> saved;

    core::Result<std::vector<install::InstallHistoryEntry>> Load() override {
        return core::Result<std::vector<install::InstallHistoryEntry>>::Success(saved);
    }

    core::Result<bool> Save(
        const std::vector<install::InstallHistoryEntry>& entries) override {
        if (fail_save) {
            return core::Result<bool>::Failure(
                {core::ErrorCode::kIoFailure, "simulated save failure", "test", false, false});
        }
        saved = entries;
        return core::Result<bool>::Success(true);
    }
};

std::string MakeTempDir() {
    const char* tmpdir = std::getenv("TMPDIR");
    std::string base = tmpdir && *tmpdir ? tmpdir : "/tmp";
    std::string tmpl = base + "/adamz-install-history-XXXXXX";
    std::vector<char> buf(tmpl.begin(), tmpl.end());
    buf.push_back('\0');
    char* created = mkdtemp(buf.data());
    Check(created != nullptr, "mkdtemp succeeded");
    return std::string(created);
}

void RemoveIfExists(const std::string& path) {
    unlink(path.c_str());
}

void TestValidation() {
    auto good = MakeEntry("system-update.1", 1000, install::InstallHistoryOutcome::kSucceeded);
    Check(install::ValidateInstallHistoryEntry(good, false).ok(), "valid entry accepted");
    Check(!install::ValidateInstallHistoryEntry(good, true).ok(),
          "zero sequence rejected when required");

    auto bad_ts = good;
    bad_ts.timestamp_unix_seconds = 0;
    Check(!install::ValidateInstallHistoryEntry(bad_ts).ok(), "zero timestamp rejected");

    auto bad_pkg = good;
    bad_pkg.package_id = "../escape";
    Check(!install::ValidateInstallHistoryEntry(bad_pkg).ok(), "path traversal package rejected");

    auto bad_digest = good;
    bad_digest.package_sha256 = "not-a-digest";
    Check(!install::ValidateInstallHistoryEntry(bad_digest).ok(), "malformed digest rejected");

    auto bad_summary = good;
    bad_summary.summary = "bad\nline";
    Check(!install::ValidateInstallHistoryEntry(bad_summary).ok(),
          "control char in summary rejected");
}

void TestRetentionAndQuery() {
    install::InstallHistoryService service(3);
    Check(service.Initialize().ok(), "in-memory init");
    Check(!service.Latest().has_value(), "empty history has no latest");

    auto r1 = service.Record(
        MakeEntry("pkg-one", 100, install::InstallHistoryOutcome::kSucceeded, "First OTA"));
    auto r2 = service.Record(
        MakeEntry("pkg-two", 200, install::InstallHistoryOutcome::kFailed, "Checksum Error"));
    auto r3 = service.Record(
        MakeEntry("pkg-three", 300, install::InstallHistoryOutcome::kCancelled, "User Cancelled"));
    auto r4 = service.Record(
        MakeEntry("pkg-four", 400, install::InstallHistoryOutcome::kSucceeded, "Second OTA"));

    Check(r1.ok() && r1.value().sequence == 1, "sequence 1 assigned");
    Check(r2.ok() && r2.value().sequence == 2, "sequence 2 assigned");
    Check(r3.ok() && r3.value().sequence == 3, "sequence 3 assigned");
    Check(r4.ok() && r4.value().sequence == 4, "sequence 4 assigned");
    Check(service.Size() == 3, "oldest-first retention keeps max 3 entries");
    Check(service.Latest().has_value() && service.Latest()->package_id == "pkg-four",
          "latest entry matches last recorded");

    auto all_newest = service.Query();
    Check(all_newest.ok() && all_newest.value().size() == 3, "query all returns 3");
    Check(all_newest.value()[0].sequence == 4 && all_newest.value()[2].sequence == 2,
          "newest-first ordering");

    install::InstallHistoryQuery oldest_q;
    oldest_q.newest_first = false;
    auto all_oldest = service.Query(oldest_q);
    Check(all_oldest.ok() && all_oldest.value()[0].sequence == 2, "oldest-first ordering");

    install::InstallHistoryQuery filter_q;
    filter_q.outcome = install::InstallHistoryOutcome::kFailed;
    filter_q.text_contains = "checksum";
    filter_q.min_timestamp_unix_seconds = 150;
    filter_q.max_timestamp_unix_seconds = 250;
    auto filtered = service.Query(filter_q);
    Check(filtered.ok() && filtered.value().size() == 1 &&
              filtered.value()[0].package_id == "pkg-two",
          "conjunctive outcome/text/time filter");

    install::InstallHistoryQuery bad_range;
    bad_range.min_timestamp_unix_seconds = 500;
    bad_range.max_timestamp_unix_seconds = 100;
    Check(!service.Query(bad_range).ok(), "inverted time range rejected");

    install::InstallHistoryQuery zero_limit;
    zero_limit.limit = 0;
    Check(!service.Query(zero_limit).ok(), "zero query limit rejected");
}

void TestExportJson() {
    auto e = MakeEntry("pkg-json", 1234, install::InstallHistoryOutcome::kPartial,
                       "quote \" and slash \\ test");
    e.sequence = 7;
    e.package_sha256 = kDigestB;
    auto json = install::ExportInstallHistoryJson({e});
    Check(json.ok(), "json export succeeded");
    Check(json.value().find("\"package_id\":\"pkg-json\"") != std::string::npos,
          "json contains package id");
    Check(json.value().find("\\\" and slash \\\\ test") != std::string::npos,
          "json escapes quotes and backslashes");
    Check(json.value().find("\"outcome\":\"partial\"") != std::string::npos,
          "json contains outcome string");

    auto too_small = install::ExportInstallHistoryJson({e}, 32);
    Check(!too_small.ok(), "export exceeding byte limit fails");
}

void TestSequenceExhaustionFailsClosed() {
    FailingStore store;
    auto entry = MakeEntry("max-seq", 100, install::InstallHistoryOutcome::kSucceeded);
    entry.sequence = UINT64_MAX;
    store.saved = {entry};
    install::InstallHistoryService service(10, &store);
    Check(!service.Initialize().ok(), "maximum persisted sequence rejected to avoid wraparound");
}

void TestStoreFailureAtomicity() {
    FailingStore store;
    install::InstallHistoryService service(10, &store);
    Check(service.Initialize().ok(), "service init with store");
    Check(service.Record(MakeEntry("ok-pkg", 10, install::InstallHistoryOutcome::kSucceeded)).ok(),
          "first record persists");

    store.fail_save = true;
    auto failed = service.Record(MakeEntry("lost-pkg", 20, install::InstallHistoryOutcome::kFailed));
    Check(!failed.ok(), "record fails when store save fails");
    Check(service.Size() == 1, "failed save leaves in-memory count unchanged");
    Check(service.Latest()->package_id == "ok-pkg", "failed save leaves latest unchanged");

    store.fail_save = false;
    auto next = service.Record(MakeEntry("next-pkg", 30, install::InstallHistoryOutcome::kSucceeded));
    Check(next.ok() && next.value().sequence == 2,
          "failed save does not consume sequence number");
}

void TestPosixStore() {
    const std::string dir = MakeTempDir();
    const std::string path = dir + "/install_history.db";
    const std::string link_path = dir + "/install_history_link.db";

    // Missing file loads as empty.
    install::PosixInstallHistoryStore store(path);
    {
        install::InstallHistoryService service(2, &store);
        Check(service.Initialize().ok() && service.Size() == 0, "missing file starts empty");
        Check(service.Record(MakeEntry("p1", 10, install::InstallHistoryOutcome::kSucceeded, "First"))
                  .ok(),
              "persist p1");
        Check(service.Record(MakeEntry("p2", 20, install::InstallHistoryOutcome::kFailed, "Second"))
                  .ok(),
              "persist p2");
        Check(service.Record(
                  MakeEntry("p3", 30, install::InstallHistoryOutcome::kRecoveryRequired, "Third"))
                  .ok(),
              "persist p3 with retention");
    }

    // Verify mode 0600.
    struct stat st {};
    Check(stat(path.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600,
          "history file written with mode 0600");

    // Reload from disk and verify monotonic sequence continues at 4.
    {
        install::InstallHistoryService reloaded(10, &store);
        Check(reloaded.Initialize().ok(), "reload succeeded");
        Check(reloaded.Size() == 2, "reloaded retention preserved");
        auto q = reloaded.Query();
        Check(q.ok() && q.value()[0].sequence == 3 && q.value()[1].sequence == 2,
              "reloaded entries and sequences match");
        auto r4 = reloaded.Record(
            MakeEntry("p4", 40, install::InstallHistoryOutcome::kVerificationFailed, "Fourth"));
        Check(r4.ok() && r4.value().sequence == 4, "sequence continues after reload");
    }

    // Symlink must be rejected.
    Check(symlink(path.c_str(), link_path.c_str()) == 0, "create test symlink");
    install::PosixInstallHistoryStore link_store(link_path);
    Check(!link_store.Load().ok(), "symlink rejected on load");
    RemoveIfExists(link_path);

    // Overly permissive mode must be rejected.
    Check(chmod(path.c_str(), 0644) == 0, "chmod to 0644");
    Check(!store.Load().ok(), "permissive mode rejected on load");
    Check(chmod(path.c_str(), 0600) == 0, "restore mode 0600");

    // Corruption must fail closed.
    {
        std::ofstream corrupt(path, std::ios::binary | std::ios::app);
        corrupt << "TAMPERED";
    }
    Check(!store.Load().ok(), "corrupted file fails closed");

    RemoveIfExists(path);
    rmdir(dir.c_str());
}

}  // namespace

int main() {
    TestValidation();
    TestRetentionAndQuery();
    TestExportJson();
    TestStoreFailureAtomicity();
    TestSequenceExhaustionFailsClosed();
    TestPosixStore();
    std::cout << "All installation history tests passed\n";
    return 0;
}
