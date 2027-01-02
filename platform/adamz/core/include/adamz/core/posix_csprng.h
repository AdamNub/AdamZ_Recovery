#pragma once

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#if !defined(__ANDROID__) || (defined(__ANDROID_API__) && __ANDROID_API__ >= 28)
#include <sys/random.h>
#endif

namespace adamz::core {

// Fills a buffer from the OS CSPRNG. bionic exposes getrandom() only from
// Android API 28; earlier targets use /dev/urandom, which is backed by the
// same kernel CSPRNG after early boot.
inline bool FillRandomBytes(std::uint8_t* data, std::size_t size) {
    std::size_t done = 0;
#if defined(__ANDROID__) && (!defined(__ANDROID_API__) || __ANDROID_API__ < 28)
    const int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st{};
    bool ok = fstat(fd, &st) == 0 && S_ISCHR(st.st_mode);
    while (ok && done < size) {
        const ssize_t count = read(fd, data + done, size - done);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { ok = false; break; }
        done += static_cast<std::size_t>(count);
    }
    if (close(fd) != 0) ok = false;
    return ok;
#else
    while (done < size) {
        const ssize_t count = getrandom(data + done, size - done, 0);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        done += static_cast<std::size_t>(count);
    }
    return true;
#endif
}

}  // namespace adamz::core
