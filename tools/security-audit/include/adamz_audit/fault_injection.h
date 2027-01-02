#pragma once

// Reusable C++17/POSIX fault-injection and isolation utilities for the
// Adamz Recovery Security & Reliability Audit Framework.
//
// NOTE: This header is strictly for isolated host audit/test harnesses and
// must never be linked into production recovery binaries.

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace adamz_audit {

enum class FaultKind {
    kNone = 0,
    kNoSpace,        // ENOSPC
    kIoError,        // EIO
    kInterrupted,    // EINTR
    kAccessDenied,   // EACCES
    kShortRead,      // Partial read count
    kShortWrite,     // Partial write count
    kFileSwapRace,   // Atomic file/symlink swap hook
    kDirRemoved,     // Parent directory unlinked/replaced mid-op
    kLockContention, // External flock contention
    kProcessKill,    // Child killed via SIGKILL / _exit
    kCorruptMeta,    // Metadata/payload byte corruption
};

struct FaultRule {
    FaultKind kind{FaultKind::kNone};
    int trigger_on_call{1};        // 1-based call index; <= 0 means every call
    std::size_t max_triggers{1};   // Max times this rule fires
    std::size_t short_limit{0};    // Byte cap for kShortRead / kShortWrite
    int err_no{0};                 // Custom errno override if non-zero
    std::string detail;
};

struct FaultDecision {
    bool triggered{false};
    FaultKind kind{FaultKind::kNone};
    int err_no{0};
    std::size_t short_limit{0};
    std::string detail;
};

inline int DefaultErrnoFor(FaultKind kind) {
    switch (kind) {
        case FaultKind::kNoSpace: return ENOSPC;
        case FaultKind::kIoError: return EIO;
        case FaultKind::kInterrupted: return EINTR;
        case FaultKind::kAccessDenied: return EACCES;
        case FaultKind::kLockContention: return EWOULDBLOCK;
        default: return 0;
    }
}

// Thread-safe fault injection controller keyed by operation/phase name.
// Tracks invocation and trigger counts so tests can assert faults actually fired.
class FaultInjector {
public:
    void Clear() {
        std::lock_guard<std::mutex> lock(mutex_);
        rules_.clear();
        call_counts_.clear();
        trigger_counts_.clear();
    }

    void AddRule(const std::string& hook, FaultRule rule) {
        if (rule.err_no == 0) {
            rule.err_no = DefaultErrnoFor(rule.kind);
        }
        std::lock_guard<std::mutex> lock(mutex_);
        rules_[hook].push_back(std::move(rule));
    }

    FaultDecision Check(const std::string& hook) {
        std::lock_guard<std::mutex> lock(mutex_);
        const int call_num = ++call_counts_[hook];
        auto it = rules_.find(hook);
        if (it == rules_.end()) {
            return {};
        }
        for (std::size_t idx = 0; idx < it->second.size(); ++idx) {
            auto& rule = it->second[idx];
            const std::string key = hook + "#" + std::to_string(idx);
            const std::size_t fired = trigger_counts_[key];
            if (rule.max_triggers > 0 && fired >= rule.max_triggers) {
                continue;
            }
            if (rule.trigger_on_call <= 0 || call_num == rule.trigger_on_call) {
                trigger_counts_[key] = fired + 1;
                return FaultDecision{true, rule.kind, rule.err_no, rule.short_limit, rule.detail};
            }
        }
        return {};
    }

    std::size_t TotalTriggersFor(const std::string& hook) const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::size_t total = 0;
        const std::string prefix = hook + "#";
        for (const auto& kv : trigger_counts_) {
            if (kv.first.rfind(prefix, 0) == 0) {
                total += kv.second;
            }
        }
        return total;
    }

    int CallCountFor(const std::string& hook) const {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = call_counts_.find(hook);
        return it == call_counts_.end() ? 0 : it->second;
    }

private:
    mutable std::mutex mutex_;
    std::map<std::string, std::vector<FaultRule>> rules_;
    std::map<std::string, int> call_counts_;
    std::map<std::string, std::size_t> trigger_counts_;
};

// Safely computes a writable temp base honoring TMPDIR (required on Android/Termux).
inline std::string ResolveTempBase() {
    const char* env = std::getenv("TMPDIR");
    if (env != nullptr && env[0] != '\0') {
        return std::string(env);
    }
    return "/tmp";
}

// Removes directory contents strictly without following symlinks outside dir_fd.
inline bool SafeRemoveDirContentsAt(int dir_fd) {
    int dup_fd = openat(dir_fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (dup_fd < 0) return false;
    DIR* dir = fdopendir(dup_fd);
    if (dir == nullptr) {
        close(dup_fd);
        return false;
    }
    bool ok = true;
    for (;;) {
        errno = 0;
        dirent* entry = readdir(dir);
        if (entry == nullptr) {
            if (errno != 0) ok = false;
            break;
        }
        if (std::strcmp(entry->d_name, ".") == 0 || std::strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        struct stat st{};
        if (fstatat(dir_fd, entry->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
            ok = false;
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            int sub_fd = openat(dir_fd, entry->d_name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
            if (sub_fd >= 0) {
                (void)fchmod(sub_fd, 0700);
                if (!SafeRemoveDirContentsAt(sub_fd)) ok = false;
                close(sub_fd);
            }
            if (unlinkat(dir_fd, entry->d_name, AT_REMOVEDIR) != 0) ok = false;
        } else {
            if (unlinkat(dir_fd, entry->d_name, 0) != 0) ok = false;
        }
    }
    closedir(dir);
    return ok;
}

class ScopedTempDir {
public:
    explicit ScopedTempDir(const std::string& prefix = "adamz-audit-") {
        std::string pattern = ResolveTempBase() + "/" + prefix + "XXXXXX";
        std::vector<char> buf(pattern.begin(), pattern.end());
        buf.push_back('\0');
        char* created = mkdtemp(buf.data());
        if (created == nullptr) {
            throw std::runtime_error("mkdtemp failed: " + std::string(std::strerror(errno)));
        }
        path_ = created;
        fd_ = open(path_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (fd_ < 0) {
            throw std::runtime_error("open tempdir failed: " + std::string(std::strerror(errno)));
        }
    }

    ~ScopedTempDir() {
        if (fd_ >= 0) {
            (void)fchmod(fd_, 0700);
            (void)SafeRemoveDirContentsAt(fd_);
            close(fd_);
            fd_ = -1;
        }
        if (!path_.empty()) {
            (void)rmdir(path_.c_str());
        }
    }

    ScopedTempDir(const ScopedTempDir&) = delete;
    ScopedTempDir& operator=(const ScopedTempDir&) = delete;

    const std::string& path() const { return path_; }
    int fd() const { return fd_; }

    std::string Join(const std::string& rel) const { return path_ + "/" + rel; }

    int MakeSubDir(const std::string& name, mode_t mode = 0700) const {
        if (mkdirat(fd_, name.c_str(), mode) != 0 && errno != EEXIST) {
            return -1;
        }
        return openat(fd_, name.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    }

private:
    std::string path_;
    int fd_{-1};
};

// Writes exact bytes using owner-private flags (for test fixture setup).
inline bool WriteFileAt(int dir_fd, const std::string& name, const std::vector<std::uint8_t>& data,
                        mode_t mode = 0600) {
    int fd = openat(dir_fd, name.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, mode);
    if (fd < 0) return false;
    std::size_t off = 0;
    bool ok = true;
    while (off < data.size()) {
        ssize_t n = write(fd, data.data() + off, data.size() - off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            ok = false;
            break;
        }
        off += static_cast<std::size_t>(n);
    }
    if (fsync(fd) != 0) ok = false;
    if (close(fd) != 0) ok = false;
    return ok;
}

inline bool WriteTextFileAt(int dir_fd, const std::string& name, const std::string& text,
                            mode_t mode = 0600) {
    return WriteFileAt(dir_fd, name,
                       std::vector<std::uint8_t>(text.begin(), text.end()), mode);
}

inline bool ReadFileAt(int dir_fd, const std::string& name, std::vector<std::uint8_t>* out,
                       std::size_t max_bytes = 16U * 1024U * 1024U) {
    if (out == nullptr) return false;
    out->clear();
    int fd = openat(dir_fd, name.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st{};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        static_cast<std::uint64_t>(st.st_size) > max_bytes) {
        close(fd);
        return false;
    }
    out->resize(static_cast<std::size_t>(st.st_size));
    std::size_t off = 0;
    bool ok = true;
    while (off < out->size()) {
        ssize_t n = read(fd, out->data() + off, out->size() - off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            ok = false;
            break;
        }
        off += static_cast<std::size_t>(n);
    }
    if (close(fd) != 0) ok = false;
    if (!ok) out->clear();
    return ok;
}

// Counts currently open file descriptors for leak detection.
inline int CountOpenFds() {
    DIR* dir = opendir("/proc/self/fd");
    if (dir == nullptr) return -1;
    int count = 0;
    while (dirent* e = readdir(dir)) {
        if (std::strcmp(e->d_name, ".") != 0 && std::strcmp(e->d_name, "..") != 0) {
            ++count;
        }
    }
    closedir(dir);
    return count;
}

// Fault-injectable I/O wrappers supporting ENOSPC, EIO, EINTR, EACCES, short reads/writes.
inline ssize_t InjectableWrite(FaultInjector& injector, const std::string& hook,
                               int fd, const void* buf, std::size_t count) {
    const FaultDecision decision = injector.Check(hook);
    if (decision.triggered) {
        if (decision.kind == FaultKind::kShortWrite) {
            const std::size_t cap = std::min(count, decision.short_limit > 0 ? decision.short_limit : std::max<std::size_t>(1, count / 2));
            return write(fd, buf, cap);
        }
        if (decision.err_no != 0) {
            errno = decision.err_no;
            return -1;
        }
    }
    return write(fd, buf, count);
}

inline ssize_t InjectableRead(FaultInjector& injector, const std::string& hook,
                              int fd, void* buf, std::size_t count) {
    const FaultDecision decision = injector.Check(hook);
    if (decision.triggered) {
        if (decision.kind == FaultKind::kShortRead) {
            const std::size_t cap = std::min(count, decision.short_limit > 0 ? decision.short_limit : std::max<std::size_t>(1, count / 2));
            return read(fd, buf, cap);
        }
        if (decision.err_no != 0) {
            errno = decision.err_no;
            return -1;
        }
    }
    return read(fd, buf, count);
}

inline int InjectableFsync(FaultInjector& injector, const std::string& hook, int fd) {
    const FaultDecision decision = injector.Check(hook);
    if (decision.triggered && decision.err_no != 0) {
        errno = decision.err_no;
        return -1;
    }
    return fsync(fd);
}

// Metadata/payload corruption helpers.
enum class CorruptionMode {
    kFlipBit,
    kTruncateHalf,
    kZeroFill,
    kOverwriteMagic,
    kLengthOverflow,
};

inline std::vector<std::uint8_t> CorruptBytes(const std::vector<std::uint8_t>& input,
                                              CorruptionMode mode,
                                              std::size_t offset = 0) {
    std::vector<std::uint8_t> out = input;
    if (out.empty()) return out;
    switch (mode) {
        case CorruptionMode::kFlipBit:
            out[offset % out.size()] ^= 0x5AU;
            break;
        case CorruptionMode::kTruncateHalf:
            out.resize(std::max<std::size_t>(1, out.size() / 2));
            break;
        case CorruptionMode::kZeroFill:
            std::fill(out.begin(), out.end(), static_cast<std::uint8_t>(0));
            break;
        case CorruptionMode::kOverwriteMagic:
            for (std::size_t i = 0; i < std::min<std::size_t>(4, out.size()); ++i) {
                out[i] = static_cast<std::uint8_t>(0xFF);
            }
            break;
        case CorruptionMode::kLengthOverflow: {
            const std::size_t pos = std::min(offset, out.size() > 4 ? out.size() - 4 : 0);
            for (std::size_t i = 0; i < std::min<std::size_t>(4, out.size() - pos); ++i) {
                out[pos + i] = 0xFF;
            }
            break;
        }
    }
    return out;
}

// Holds an exclusive flock(2) on a lock file inside a forked child process to
// simulate true cross-process lock contention (flock locks are per-open-file-description).
class LockContentionGuard {
public:
    explicit LockContentionGuard(const std::string& lock_path) : lock_path_(lock_path) {
        int ready_pipe[2] = {-1, -1};
        if (pipe2(ready_pipe, O_CLOEXEC) != 0) {
            throw std::runtime_error("pipe2 failed");
        }
        if (pipe2(release_pipe_, O_CLOEXEC) != 0) {
            close(ready_pipe[0]);
            close(ready_pipe[1]);
            throw std::runtime_error("pipe2 failed");
        }
        pid_ = fork();
        if (pid_ < 0) {
            close(ready_pipe[0]);
            close(ready_pipe[1]);
            close(release_pipe_[0]);
            close(release_pipe_[1]);
            throw std::runtime_error("fork failed");
        }
        if (pid_ == 0) {
            close(ready_pipe[0]);
            close(release_pipe_[1]);
            int fd = open(lock_path_.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
            char status = '0';
            if (fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0) {
                status = '1';
            }
            (void)write(ready_pipe[1], &status, 1);
            close(ready_pipe[1]);
            char release = 0;
            (void)read(release_pipe_[0], &release, 1);
            close(release_pipe_[0]);
            if (fd >= 0) close(fd);
            _exit(status == '1' ? 0 : 1);
        }
        close(ready_pipe[1]);
        close(release_pipe_[0]);
        release_pipe_[0] = -1;
        char status = '0';
        const ssize_t n = read(ready_pipe[0], &status, 1);
        close(ready_pipe[0]);
        locked_ = (n == 1 && status == '1');
    }

    ~LockContentionGuard() { Release(); }

    LockContentionGuard(const LockContentionGuard&) = delete;
    LockContentionGuard& operator=(const LockContentionGuard&) = delete;

    bool is_locked() const { return locked_; }

    void Release() {
        if (release_pipe_[1] >= 0) {
            char b = 'R';
            (void)write(release_pipe_[1], &b, 1);
            close(release_pipe_[1]);
            release_pipe_[1] = -1;
        }
        if (pid_ > 0) {
            int status = 0;
            while (waitpid(pid_, &status, 0) < 0 && errno == EINTR) {}
            pid_ = -1;
        }
        locked_ = false;
    }

private:
    std::string lock_path_;
    int release_pipe_[2]{-1, -1};
    pid_t pid_{-1};
    bool locked_{false};
};

// Runs a multi-phase function in a forked child process. The child receives a
// trigger callback; calling TerminateNow() immediately sends SIGKILL to simulate
// abrupt process termination / power loss at an exact transaction phase boundary.
struct ForkedTerminationResult {
    bool exited_normally{false};
    bool killed_by_signal{false};
    int exit_code{-1};
    int term_signal{0};
};

inline ForkedTerminationResult RunWithForkedTermination(const std::function<void()>& fn) {
    pid_t pid = fork();
    if (pid < 0) {
        return {};
    }
    if (pid == 0) {
        fn();
        _exit(0);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    ForkedTerminationResult res;
    if (WIFEXITED(status)) {
        res.exited_normally = true;
        res.exit_code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        res.killed_by_signal = true;
        res.term_signal = WTERMSIG(status);
    }
    return res;
}

inline void SimulateCrashNow(bool use_sigkill = true) {
    if (use_sigkill) {
        kill(getpid(), SIGKILL);
    }
    _exit(137);
}

// Replaces target_name inside dir_fd with a symlink to decoy_target to simulate
// a file-replacement race / TOCTOU swap.
inline bool InjectSymlinkSwap(int dir_fd, const std::string& target_name,
                              const std::string& decoy_target) {
    const std::string tmp_link = ".adamz-audit-swap-link";
    (void)unlinkat(dir_fd, tmp_link.c_str(), 0);
    if (symlinkat(decoy_target.c_str(), dir_fd, tmp_link.c_str()) != 0) {
        return false;
    }
    if (renameat(dir_fd, tmp_link.c_str(), dir_fd, target_name.c_str()) != 0) {
        (void)unlinkat(dir_fd, tmp_link.c_str(), 0);
        return false;
    }
    return true;
}

// Removes and recreates a directory path to simulate mount replacement / stale dirfd.
inline bool InjectDirectoryReplacement(const std::string& dir_path, const std::string& moved_aside_path) {
    if (rename(dir_path.c_str(), moved_aside_path.c_str()) != 0) {
        return false;
    }
    if (mkdir(dir_path.c_str(), 0700) != 0) {
        (void)rename(moved_aside_path.c_str(), dir_path.c_str());
        return false;
    }
    return true;
}

}  // namespace adamz_audit
