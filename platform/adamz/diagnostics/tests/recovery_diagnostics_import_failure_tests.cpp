#include "adamz/diagnostics/recovery_diagnostics_startup.h"
#include "adamz/diagnostics/posix_rom_diagnostic_archive_sink.h"
#include "adamz/diagnostics/posix_rom_diagnostic_spool.h"
#include <cassert>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {
using namespace adamz::diagnostics;
class Clock final : public IBootDiagnosticsClock {
public:
    std::uint64_t NowUnixSeconds() const override { return 1700009999; }
};
class RejectingSink final : public IRomDiagnosticImportSink {
public:
    bool Commit(const RomDiagnosticRecord&) override { ++calls; return false; }
    unsigned calls{0};
};
struct Fixture {
    std::string archive, pstore, spool;
    explicit Fixture(const char* suffix) {
        char a[]="/tmp/adamz-import-fail-archive-XXXXXX";
        char p[]="/tmp/adamz-import-fail-pstore-XXXXXX";
        char s[]="/tmp/adamz-import-fail-spool-XXXXXX";
        char* ap=mkdtemp(a); char* pp=mkdtemp(p); char* sp=mkdtemp(s);
        assert(ap&&pp&&sp); archive=ap; pstore=pp; spool=sp;
        assert(chmod(archive.c_str(),0700)==0);
        assert(chmod(pstore.c_str(),0700)==0);
        assert(chmod(spool.c_str(),0700)==0);
        (void)suffix;
    }
    void Cleanup(const std::string& id) {
        unlink((archive+"/"+id+".azdr").c_str());
        unlink((archive+"/boot-diagnostics.bin").c_str());
        unlink((archive+"/boot-diagnostics.lock").c_str());
        unlink((spool+"/"+id+".azdr").c_str());
        unlink((spool+"/.adamz-rom-spool.lock").c_str());
        assert(rmdir(pstore.c_str())==0);
        assert(rmdir(spool.c_str())==0);
        assert(rmdir(archive.c_str())==0);
    }
};
RomDiagnosticRecord MakeRecord(const std::string& id) {
    RomDiagnosticRecord r;
    r.type=RomDiagnosticRecordType::kBootFailure;
    r.record_id=id; r.timestamp_unix_ms=1700000000000ULL;
    r.monotonic_elapsed_ms=0; r.rom_install_id="trusted-install";
    r.rom_fingerprint="test/device:15/BUILD/userdebug";
    r.boot_session_id="rom-session"; r.sequence=1; r.source="agent";
    const std::string payload="previous boot incomplete";
    r.payload.assign(payload.begin(),payload.end());
    return r;
}
void Prepare(Fixture& f,const std::string& id) {
    PosixRomDiagnosticSpool spool(f.spool);
    assert(spool.Initialize());
    assert(spool.Append(MakeRecord(id)));
}
RecoveryDiagnosticsStartupReport Start(Fixture& f, PosixRomDiagnosticImporter* importer) {
    static Clock clock;
    PosixBootDiagnosticsStore store(f.archive);
    BootDiagnosticsRecorder recorder(store,clock);
    PosixPstoreCollector pstore(f.pstore,f.archive);
    RecoveryDiagnosticsStartup startup(store,recorder,pstore,"recovery-test-session");
    startup.SetRomImporter(importer);
    return startup.Start(1700009999);
}
void MissingCapabilityDoesNotBlockStartup() {
    Fixture f("missing");
    RecoveryDiagnosticsStartupReport report=Start(f,nullptr);
    assert(report.store_ready&&report.session_started&&report.startup_event_recorded);
    assert(!report.rom_import_attempted&&!report.rom_import_succeeded);
    f.Cleanup("unused");
}
void WrongOwnerRetainsSource() {
    Fixture f("owner"); const std::string id="wrong-owner-record";
    Prepare(f,id); PosixRomDiagnosticArchiveSink sink(f.archive);
    const uid_t wrong=geteuid()==0?1:0;
    PosixRomDiagnosticImporter importer(f.spool,wrong,sink);
    const auto report=Start(f,&importer);
    assert(report.store_ready&&report.session_started);
    assert(report.rom_import_attempted&&!report.rom_import_succeeded);
    assert(report.rom_records_imported==0);
    // Owner rejection happens before enumeration, so remaining is unknown.
    assert(access((f.spool+"/"+id+".azdr").c_str(),F_OK)==0);
    assert(access((f.archive+"/"+id+".azdr").c_str(),F_OK)!=0);
    f.Cleanup(id);
}
void FailedSinkRetainsSourceAndCanRetry() {
    Fixture f("sink"); const std::string id="sink-failure-record";
    Prepare(f,id); RejectingSink rejecting;
    PosixRomDiagnosticImporter failed(f.spool,geteuid(),rejecting);
    const auto report=Start(f,&failed);
    assert(report.store_ready&&report.session_started);
    assert(report.rom_import_attempted&&!report.rom_import_succeeded);
    assert(report.rom_records_imported==0&&report.rom_records_remaining==1);
    assert(rejecting.calls==1);
    assert(access((f.spool+"/"+id+".azdr").c_str(),F_OK)==0);
    PosixRomDiagnosticArchiveSink durable(f.archive);
    PosixRomDiagnosticImporter retry(f.spool,geteuid(),durable);
    RomDiagnosticImportResult result;
    assert(retry.ImportAvailable(&result));
    assert(result.imported==1&&result.remaining==0);
    assert(access((f.spool+"/"+id+".azdr").c_str(),F_OK)!=0);
    assert(access((f.archive+"/"+id+".azdr").c_str(),F_OK)==0);
    f.Cleanup(id);
}
void CorruptRecordIsRetained() {
    Fixture f("corrupt"); const std::string id="corrupt-record";
    Prepare(f,id);
    const std::string path=f.spool+"/"+id+".azdr";
    const int fd=open(path.c_str(),O_WRONLY|O_TRUNC|O_CLOEXEC);
    assert(fd>=0); const char bad[]="not-an-azdr-record";
    assert(write(fd,bad,sizeof(bad)-1)==static_cast<ssize_t>(sizeof(bad)-1));
    assert(close(fd)==0);
    PosixRomDiagnosticArchiveSink sink(f.archive);
    PosixRomDiagnosticImporter importer(f.spool,geteuid(),sink);
    const auto report=Start(f,&importer);
    assert(report.store_ready&&report.session_started);
    assert(report.rom_import_attempted&&!report.rom_import_succeeded);
    assert(report.rom_records_imported==0);
    assert(access(path.c_str(),F_OK)==0);
    assert(access((f.archive+"/"+id+".azdr").c_str(),F_OK)!=0);
    f.Cleanup(id);
}
}
int main() {
    MissingCapabilityDoesNotBlockStartup();
    WrongOwnerRetainsSource();
    FailedSinkRetainsSourceAndCanRetry();
    CorruptRecordIsRetained();
    return 0;
}
