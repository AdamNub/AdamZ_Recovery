#include "adamz/diagnostics/posix_rom_diagnostic_spool.h"
#include "adamz/diagnostics/posix_rom_diagnostics_identity_provider.h"
#include "adamz/diagnostics/rom_diagnostics_agent.h"
#include "adamz/diagnostics/rom_diagnostics_capture.h"

#include <sys/system_properties.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <string>
#include <vector>

namespace {
using namespace adamz::diagnostics;
constexpr std::size_t kLogcatLimit = 96U * 1024U;
constexpr std::size_t kFileLimit = 64U * 1024U;
constexpr unsigned kCaptureIntervalSeconds = 120;
constexpr std::size_t kMaxTombstonesPerPass = 8;
constexpr std::size_t kMaxPstorePerPass = 16;
volatile sig_atomic_t g_stop = 0;

void StopHandler(int) { g_stop = 1; }

class AndroidClock final : public IRomDiagnosticsClock {
public:
    std::uint64_t NowUnixMilliseconds() const override {
        timespec ts{};
        if (clock_gettime(CLOCK_REALTIME, &ts) != 0) return 0;
        return static_cast<std::uint64_t>(ts.tv_sec) * 1000U +
               static_cast<std::uint64_t>(ts.tv_nsec / 1000000L);
    }
    std::uint64_t NowMonotonicMilliseconds() const override {
        timespec ts{};
        if (clock_gettime(CLOCK_BOOTTIME, &ts) != 0) return 0;
        return static_cast<std::uint64_t>(ts.tv_sec) * 1000U +
               static_cast<std::uint64_t>(ts.tv_nsec / 1000000L);
    }
};

class AndroidFingerprint final : public IRomDiagnosticsFingerprintProvider {
public:
    bool ReadFingerprint(std::string* fingerprint) const override {
        if (fingerprint == nullptr) return false;
        std::array<char, PROP_VALUE_MAX> value{};
        const int length = __system_property_get("ro.build.fingerprint", value.data());
        if (length <= 0 || static_cast<std::size_t>(length) >= value.size()) return false;
        fingerprint->assign(value.data(), static_cast<std::size_t>(length));
        return true;
    }
};

bool ReadBoundedFileAt(int dirfd, const char* name, std::vector<std::uint8_t>* bytes,
                       std::size_t limit, struct stat* metadata) {
    if (bytes == nullptr || name == nullptr) return false;
    const int fd = openat(dirfd, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st{};
    bool ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_nlink == 1 &&
              st.st_size >= 0 && static_cast<std::uint64_t>(st.st_size) <= limit;
    if (ok) {
        bytes->assign(static_cast<std::size_t>(st.st_size), 0);
        std::size_t offset = 0;
        while (offset < bytes->size()) {
            const ssize_t n = read(fd, bytes->data() + offset, bytes->size() - offset);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { ok = false; break; }
            offset += static_cast<std::size_t>(n);
        }
    }
    if (close(fd) != 0) ok = false;
    if (!ok) bytes->clear();
    if (ok && metadata != nullptr) *metadata = st;
    return ok;
}

bool RunLogcat(std::vector<std::uint8_t>* output) {
    if (output == nullptr) return false;
    output->clear();
    int pipefd[2];
    if (pipe2(pipefd, O_CLOEXEC | O_NONBLOCK) != 0) return false;
    const pid_t child = fork();
    if (child < 0) { close(pipefd[0]); close(pipefd[1]); return false; }
    if (child == 0) {
        close(pipefd[0]);
        const int flags = fcntl(pipefd[1], F_GETFL);
        if (flags >= 0) (void)fcntl(pipefd[1], F_SETFL, flags & ~O_NONBLOCK);
        if (dup2(pipefd[1], STDOUT_FILENO) < 0 ||
            dup2(pipefd[1], STDERR_FILENO) < 0) _exit(126);
        close(pipefd[1]);
        execl("/system/bin/logcat", "logcat", "-d", "-v", "threadtime",
              "-b", "main", "-b", "system", "-b", "crash", "-t", "500",
              static_cast<char*>(nullptr));
        _exit(127);
    }
    close(pipefd[1]);
    bool eof = false;
    bool timed_out = false;
    timespec start{};
    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0) {
        close(pipefd[0]);
        (void)kill(child, SIGKILL);
        int ignored = 0;
        (void)waitpid(child, &ignored, 0);
        return false;
    }
    while (!eof && output->size() <= kLogcatLimit) {
        pollfd pfd{pipefd[0], POLLIN | POLLHUP, 0};
        const int ready = poll(&pfd, 1, 1000);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0) break;
        timespec current{};
        if (ready == 0 && clock_gettime(CLOCK_MONOTONIC, &current) == 0) {
            const std::int64_t elapsed_ms =
                static_cast<std::int64_t>(current.tv_sec - start.tv_sec) * 1000 +
                static_cast<std::int64_t>(current.tv_nsec - start.tv_nsec) / 1000000;
            if (elapsed_ms >= 10000) {
                timed_out = true;
                break;
            }
        }
        if (ready > 0) {
            std::array<std::uint8_t, 8192> buffer{};
            const ssize_t n = read(pipefd[0], buffer.data(), buffer.size());
            if (n > 0) {
                const std::size_t take = std::min(static_cast<std::size_t>(n),
                    kLogcatLimit + 1U - std::min(output->size(), kLogcatLimit + 1U));
                output->insert(output->end(), buffer.begin(), buffer.begin() + take);
            } else if (n == 0) {
                eof = true;
            } else if (errno != EAGAIN && errno != EINTR) {
                break;
            }
        }
    }
    close(pipefd[0]);
    const bool capped = output->size() > kLogcatLimit;
    if (!eof || timed_out || capped) (void)kill(child, SIGKILL);
    int status = 0;
    pid_t waited;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited < 0 && errno == EINTR);
    if (capped) output->resize(kLogcatLimit);
    if (timed_out) {
        static constexpr char marker[] = "\n[Adamz: logcat capture timed out]\n";
        output->insert(output->end(), marker, marker + sizeof(marker) - 1);
    } else if (capped) {
        static constexpr char marker[] = "\n[Adamz: logcat output capped at 96 KiB]\n";
        output->insert(output->end(), marker, marker + sizeof(marker) - 1);
    }
    return !output->empty() &&
           ((waited == child && WIFEXITED(status) && WEXITSTATUS(status) == 0) ||
            timed_out || capped);
}


bool AlreadyCaptured(PosixRomDiagnosticSpool& spool, RomDiagnosticRecordType type,
                     const std::string& source,
                     const std::vector<std::uint8_t>& payload) {
    std::vector<RomDiagnosticRecord> records;
    if (!spool.ReadAll(&records)) return false;
    for (const auto& record : records) {
        if (record.type == type && record.source == source && record.payload == payload)
            return true;
    }
    return false;
}

void RecordAgentStatus(RomDiagnosticsAgent* agent, PosixRomDiagnosticSpool& spool,
                       const std::string& source, const std::string& status) {
    if (agent == nullptr || source.empty() || status.empty()) return;
    const std::string message = "source=" + source + ";status=" + status;
    std::vector<std::uint8_t> payload(message.begin(), message.end());
    if (AlreadyCaptured(spool, RomDiagnosticRecordType::kAgentStatus, "agent", payload))
        return;
    (void)agent->RecordCapture(RomDiagnosticRecordType::kAgentStatus, "agent", payload);
}


void CaptureTombstones(const std::string& path, RomDiagnosticsAgent* agent,
                       PosixRomDiagnosticSpool& spool) {
    const int dirfd = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (dirfd < 0) { RecordAgentStatus(agent, spool, "tombstone", "directory_unavailable"); return; }
    const int copy = dup(dirfd);
    DIR* dir = copy >= 0 ? fdopendir(copy) : nullptr;
    if (dir == nullptr) {
        if (copy >= 0) close(copy);
        close(dirfd);
        RecordAgentStatus(agent, spool, "tombstone", "enumeration_unavailable");
        return;
    }
    std::size_t captured = 0;
    for (;;) {
        errno = 0;
        dirent* entry = readdir(dir);
        if (entry == nullptr || captured >= kMaxTombstonesPerPass) break;
        if (std::strncmp(entry->d_name, "tombstone_", 10) != 0) continue;
        struct stat st{};
        if (fstatat(dirfd, entry->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0 ||
            !S_ISREG(st.st_mode) || st.st_size <= 0 ||
            static_cast<std::uint64_t>(st.st_size) > kFileLimit) {
            RecordAgentStatus(agent, spool, "tombstone", "metadata_rejected");
            continue;
        }
        std::vector<std::uint8_t> bytes;
        struct stat opened{};
        if (!ReadBoundedFileAt(dirfd, entry->d_name, &bytes, kFileLimit, &opened)) {
            RecordAgentStatus(agent, spool, "tombstone", "read_failed");
            continue;
        }
        std::vector<std::uint8_t> payload;
        if (!BuildFileCapturePayload(entry->d_name,
                static_cast<std::int64_t>(opened.st_mtime), bytes.size(), bytes,
                kFileLimit + 512U, &payload)) {
            RecordAgentStatus(agent, spool, "tombstone", "payload_rejected");
            continue;
        }
        if (AlreadyCaptured(spool, RomDiagnosticRecordType::kTombstone,
                            "tombstone", payload)) continue;
        if (agent->RecordCapture(RomDiagnosticRecordType::kTombstone,
                                 "tombstone", payload)) ++captured;
        else RecordAgentStatus(agent, spool, "tombstone", "record_write_failed");
    }
    const bool enumeration_failed = errno != 0;
    closedir(dir);
    close(dirfd);
    if (enumeration_failed)
        RecordAgentStatus(agent, spool, "tombstone", "enumeration_failed");
}

bool IsPstoreName(const char* name) {
    return std::strncmp(name, "console-ramoops", 15) == 0 ||
           std::strncmp(name, "dmesg-ramoops", 13) == 0 ||
           std::strncmp(name, "pmsg-ramoops", 12) == 0 ||
           std::strncmp(name, "ftrace-ramoops", 14) == 0 ||
           std::strncmp(name, "dmesg-erst", 10) == 0;
}

void CapturePstore(const std::string& path, RomDiagnosticsAgent* agent,
                   PosixRomDiagnosticSpool& spool) {
    const int dirfd = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (dirfd < 0) { RecordAgentStatus(agent, spool, "pstore", "directory_unavailable"); return; }
    const int copy = dup(dirfd);
    DIR* dir = copy >= 0 ? fdopendir(copy) : nullptr;
    if (dir == nullptr) {
        if (copy >= 0) close(copy);
        close(dirfd);
        RecordAgentStatus(agent, spool, "pstore", "enumeration_unavailable");
        return;
    }
    std::size_t captured = 0;
    for (;;) {
        errno = 0;
        dirent* entry = readdir(dir);
        if (entry == nullptr || captured >= kMaxPstorePerPass) break;
        if (!IsPstoreName(entry->d_name)) continue;
        std::vector<std::uint8_t> bytes;
        struct stat st{};
        if (!ReadBoundedFileAt(dirfd, entry->d_name, &bytes, kFileLimit, &st) ||
            bytes.empty()) {
            RecordAgentStatus(agent, spool, "pstore", "read_failed");
            continue;
        }
        std::vector<std::uint8_t> payload;
        if (!BuildFileCapturePayload(entry->d_name,
                static_cast<std::int64_t>(st.st_mtime), bytes.size(), bytes,
                kFileLimit + 512U, &payload)) {
            RecordAgentStatus(agent, spool, "pstore", "payload_rejected");
            continue;
        }
        if (AlreadyCaptured(spool, RomDiagnosticRecordType::kPstoreReference,
                            "pstore", payload)) continue;
        if (agent->RecordCapture(RomDiagnosticRecordType::kPstoreReference,
                                 "pstore", payload)) ++captured;
        else RecordAgentStatus(agent, spool, "pstore", "record_write_failed");
    }
    const bool enumeration_failed = errno != 0;
    closedir(dir);
    close(dirfd);
    if (enumeration_failed)
        RecordAgentStatus(agent, spool, "pstore", "enumeration_failed");
}

bool IsBootComplete() {
    std::array<char, PROP_VALUE_MAX> value{};
    const int length = __system_property_get("sys.boot_completed", value.data());
    return length == 1 && value[0] == '1';
}

void CaptureLogs(RomDiagnosticsAgent* agent, PosixRomDiagnosticSpool& spool) {
    std::vector<std::uint8_t> logs;
    if (!RunLogcat(&logs) || logs.empty()) {
        RecordAgentStatus(agent, spool, "logcat", "capture_failed_or_empty");
        return;
    }
    if (!AlreadyCaptured(spool, RomDiagnosticRecordType::kLogSnapshot, "logcat", logs) &&
        !agent->RecordCapture(RomDiagnosticRecordType::kLogSnapshot, "logcat", logs))
        RecordAgentStatus(agent, spool, "logcat", "record_write_failed");
    const std::string text(logs.begin(), logs.end());
    std::vector<std::uint8_t> failures;
    (void)ExtractServiceFailureLines(text, 16U * 1024U, &failures);
    if (!failures.empty() &&
        !AlreadyCaptured(spool, RomDiagnosticRecordType::kServiceFailure, "init", failures) &&
        !agent->RecordCapture(RomDiagnosticRecordType::kServiceFailure, "init", failures))
        RecordAgentStatus(agent, spool, "init", "service_failure_record_write_failed");
}

bool ParseArgs(int argc, char** argv, std::string* spool, std::string* install,
               std::string* boot, std::string* tombstones, std::string* pstore,
               std::string* recovery_archive, uid_t* recovery_archive_uid) {
    if (!spool || !install || !boot || !tombstones || !pstore ||
        !recovery_archive || !recovery_archive_uid ||
        argc < 2 || (argc - 1) % 2 != 0) return false;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string key(argv[i]);
        const std::string value(argv[i + 1]);
        if (key == "--spool-dir") *spool = value;
        else if (key == "--install-id") *install = value;
        else if (key == "--boot-id") *boot = value;
        else if (key == "--tombstones") *tombstones = value;
        else if (key == "--pstore") *pstore = value;
        else if (key == "--recovery-archive") *recovery_archive = value;
        else if (key == "--recovery-archive-uid") {
            char* end = nullptr;
            errno = 0;
            const unsigned long parsed = std::strtoul(value.c_str(), &end, 10);
            if (errno != 0 || end == value.c_str() || *end != '\0' ||
                parsed == 0 || parsed > UINT32_MAX) return false;
            *recovery_archive_uid = static_cast<uid_t>(parsed);
        } else return false;
    }
    if (recovery_archive->empty() != (*recovery_archive_uid == 0)) return false;
    return !spool->empty() && !install->empty() && !boot->empty() &&
           !tombstones->empty() && !pstore->empty();
}
}  // namespace

int main(int argc, char** argv) {
    std::string spool_path, install_path, boot_path, tombstone_path, pstore_path;
    std::string recovery_archive_path;
    uid_t recovery_archive_uid = 0;
    if (!ParseArgs(argc, argv, &spool_path, &install_path, &boot_path,
                   &tombstone_path, &pstore_path, &recovery_archive_path,
                   &recovery_archive_uid)) return 2;
    struct sigaction action{};
    action.sa_handler = StopHandler;
    sigemptyset(&action.sa_mask);
    (void)sigaction(SIGTERM, &action, nullptr);
    (void)sigaction(SIGINT, &action, nullptr);

    PosixRomDiagnosticSpool spool(spool_path);
    if (!recovery_archive_path.empty())
        (void)spool.ConfigureSharedRetention(recovery_archive_path, recovery_archive_uid);
    AndroidFingerprint fingerprint;
    PosixRomDiagnosticsIdentityProvider identity(
        install_path, boot_path, geteuid(), 0, fingerprint);
    AndroidClock clock;
    RomDiagnosticsAgent agent(spool, identity, clock);
    while (!g_stop && !agent.StartBootAttempt()) {
        // The install identity is provisioned by the trusted ROM installer.
        // Wait for that handoff; never synthesize an install ID here.
        sleep(5);
    }
    if (g_stop) return 0;

    bool boot_complete_recorded = !agent.active();
    std::uint64_t last_capture = 0;
    while (!g_stop) {
        const std::uint64_t now = clock.NowMonotonicMilliseconds();
        if (last_capture == 0 || now - last_capture >=
                static_cast<std::uint64_t>(kCaptureIntervalSeconds) * 1000U) {
            CaptureLogs(&agent, spool);
            CaptureTombstones(tombstone_path, &agent, spool);
            CapturePstore(pstore_path, &agent, spool);
            last_capture = now;
        }
        if (!boot_complete_recorded && IsBootComplete()) {
            (void)agent.RecordBootComplete();
            boot_complete_recorded = true;
        }
        for (unsigned i = 0; i < 5 && !g_stop; ++i) sleep(1);
    }
    return 0;
}
