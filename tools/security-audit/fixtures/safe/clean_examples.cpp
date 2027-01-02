// ISOLATED TEST FIXTURE — safe patterns and documented suppressions.
// static_security_audit.py --self-test asserts zero unsuppressed findings here.

#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdint>
#include <limits>
#include <vector>

bool SafeOpenAndWrite(int dir_fd, const char* name, const std::uint8_t* data, std::size_t len) {
    constexpr std::size_t kMaxBytes = 4096;
    if (len > kMaxBytes) return false;
    int fd = openat(dir_fd, name, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return false;
    const ssize_t n = write(fd, data, len);
    const int synced = fsync(fd);
    const int closed = close(fd);
    return n == static_cast<ssize_t>(len) && synced == 0 && closed == 0;
}

bool SafeDocumentedSuppression(int fd) {
    // adamz-audit-allow: SA-SYS-001 reason=best-effort diagnostic fsync after prior validated write
    (void)fsync(fd);
    return true;
}

void SafeLogging(int operation_count) {
    printf("completed_operations=%d\n", operation_count);
}
