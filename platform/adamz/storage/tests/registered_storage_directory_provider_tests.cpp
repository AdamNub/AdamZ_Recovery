#include "adamz/storage/registered_storage_directory_provider.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <stdexcept>
#include <thread>

using namespace adamz::storage;
namespace core = adamz::core;

namespace {
class FailingMountIdentityVerifier final : public IStorageMountIdentityVerifier {
public:
    core::Result<bool> Verify(
        int, const StorageMountIdentity&) const override {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kIoFailure, "fixture identity evidence unavailable",
             "fixture-mount-verifier", true, false});
    }
};

class ThrowingMountIdentityVerifier final : public IStorageMountIdentityVerifier {
public:
    core::Result<bool> Verify(
        int, const StorageMountIdentity&) const override {
        throw std::runtime_error("fixture verifier exception");
    }
};

void Check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << std::endl;
        std::abort();
    }
}
}  // namespace

int main() {
    char root_template[] = "/tmp/adamz-registered-storage-XXXXXX";
    char* root = mkdtemp(root_template);
    if (!root) return 1;
    const int directory_fd = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (directory_fd < 0) return 2;

    char file_path[512]{};
    snprintf(file_path, sizeof(file_path), "%s/not-a-directory", root);
    const int file_fd = open(file_path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (file_fd < 0) return 3;

    const StorageLocation location{"provider.test", "opaque-location-1"};
    RegisteredStorageDirectoryProvider provider;
    Check(!provider.OpenLocationDirectory(location).ok(),
          "unregistered opaque location is unavailable");
    Check(!provider.Register(location, file_fd, 1).ok(),
          "regular file descriptors cannot be registered as storage roots");
    Check(!provider.Register(location, directory_fd, 0).ok(),
          "zero mount generation is rejected");

    Check(!IsValidStorageMountIdentity(
              {"fixture-id", 0, 9, true}),
          "restart-stable identity requires nonzero device and inode evidence");
    Check(!provider.Register(location, directory_fd, 1,
              {"fixture-id", 0, 9, true}).ok(),
          "partial persistent identity evidence is rejected at registration");
    Check(!provider.Register(location, directory_fd, 1,
              {"fixture-id", 7, 9, false}).ok(),
          "identity fields cannot be supplied without restart-stability qualification");
    Check(!provider.Register(location, directory_fd, 1,
              {"fixture-id", 7, 9, true}).ok(),
          "restart-stable identity is rejected when no platform verifier is injected");

    struct stat root_info {};
    Check(fstat(directory_fd, &root_info) == 0,
          "fixture root descriptor metadata is available");
    FailingMountIdentityVerifier failing_verifier;
    RegisteredStorageDirectoryProvider failing_provider(&failing_verifier);
    auto verifier_error = failing_provider.Register(
        location, directory_fd, 1,
        {"fixture-filesystem-id",
         static_cast<std::uint64_t>(root_info.st_dev),
         static_cast<std::uint64_t>(root_info.st_ino), true});
    Check(!verifier_error.ok() &&
          verifier_error.error().code == core::ErrorCode::kIoFailure &&
          verifier_error.error().message == "fixture identity evidence unavailable" &&
          verifier_error.error().diagnostic_reference == "fixture-mount-verifier" &&
          verifier_error.error().retryable,
          "platform verifier errors are propagated without being converted to acceptance");

    ThrowingMountIdentityVerifier throwing_verifier;
    RegisteredStorageDirectoryProvider throwing_provider(&throwing_verifier);
    auto thrown_verifier = throwing_provider.Register(
        location, directory_fd, 1,
        {"fixture-filesystem-id",
         static_cast<std::uint64_t>(root_info.st_dev),
         static_cast<std::uint64_t>(root_info.st_ino), true});
    Check(!thrown_verifier.ok() &&
          thrown_verifier.error().code == core::ErrorCode::kInternalError,
          "exceptions from platform identity verifiers fail closed");

    auto registered = provider.Register(location, directory_fd, 1);
    Check(registered.ok() && registered.value(),
          "trusted directory descriptor registers successfully");
    Check(!provider.Register(location, directory_fd, 2).ok(),
          "duplicate active registration is rejected");

    auto opened = provider.OpenLocationDirectory(location);
    Check(opened.ok() && opened.value().fd >= 0 &&
          opened.value().mount_generation == 1,
          "open returns an owned descriptor and the registered generation");
    Check((fcntl(opened.value().fd, F_GETFD) & FD_CLOEXEC) != 0,
          "returned descriptors are close-on-exec");
    Check(opened.value().mount_identity.filesystem_identity.empty() &&
          opened.value().mount_identity.root_device_id == 0 &&
          opened.value().mount_identity.root_inode_id == 0 &&
          !opened.value().mount_identity.stable_across_restart,
          "generic registered provider leaves persistent filesystem identity unknown");
    Check(opened.value().mount_generation == 1,
          "process-local mount generation is not promoted to persistent identity evidence");

    Check(!provider.Quiesce(location, 1, std::chrono::milliseconds(20)),
          "descriptor drain timeout fails closed instead of waiting forever");
    Check(!provider.OpenLocationDirectory(location).ok(),
          "timed-out quiescence continues rejecting new opens");
    std::atomic<bool> quiesce_started{false};
    std::atomic<bool> quiesce_finished{false};
    bool quiesced = false;
    std::thread quiescer([&] {
        quiesce_started.store(true);
        quiesced = provider.Quiesce(location, 1);
        quiesce_finished.store(true);
    });
    while (!quiesce_started.load()) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    Check(!quiesce_finished.load(),
          "quiescence waits while a caller still owns a directory handle");
    Check(!provider.OpenLocationDirectory(location).ok(),
          "quiescing locations reject new directory opens");
    close(opened.value().fd);
    opened.value().lifetime.reset();
    quiescer.join();
    Check(quiesced && quiesce_finished.load(),
          "quiescence completes after the last descriptor lease is released");
    Check(provider.Unregister(location), "unregister closes retained mount descriptor");
    Check(!provider.OpenLocationDirectory(location).ok(),
          "unregistered location fails closed");
    Check(!provider.Register(location, directory_fd, 1).ok(),
          "old mount generation cannot be reused after unmount");
    Check(provider.Register(location, directory_fd, 2).ok(),
          "new mount incarnation registers with a strictly newer generation");

    auto remounted = provider.OpenLocationDirectory(location);
    Check(remounted.ok() && remounted.value().mount_generation == 2,
          "reopened location exposes only the new mount generation");
    Check(!provider.Unregister(location, std::chrono::milliseconds(20)),
          "unregister timeout fails closed while a directory handle is leased");
    Check(!provider.OpenLocationDirectory(location).ok(),
          "timed-out unregister keeps the location closed to new opens");
    close(remounted.value().fd);
    remounted.value().lifetime.reset();
    Check(provider.Unregister(location),
          "unregister can be retried after the final directory lease is released");
    Check(!provider.OpenLocationDirectory(location).ok(),
          "successful retry removes the registration");


    // A returned operation lease must not retain a raw pointer to the provider.
    // Destroying the broker closes its retained root descriptor without waiting
    // forever; the caller-owned duplicate remains valid until explicitly closed.
    StorageDirectoryHandle surviving_handle;
    {
        RegisteredStorageDirectoryProvider short_lived_provider;
        Check(short_lived_provider.Register(location, directory_fd, 1).ok(),
              "short-lived broker registers a directory");
        auto short_lived_open = short_lived_provider.OpenLocationDirectory(location);
        Check(short_lived_open.ok(), "short-lived broker returns a leased descriptor");
        surviving_handle = std::move(short_lived_open.value());
    }
    struct stat surviving_info {};
    Check(surviving_handle.fd >= 0 && fstat(surviving_handle.fd, &surviving_info) == 0 &&
          S_ISDIR(surviving_info.st_mode),
          "caller descriptor remains independently owned after broker destruction");
    surviving_handle.lifetime.reset();
    close(surviving_handle.fd);

    close(file_fd);
    close(directory_fd);
    unlink(file_path);
    Check(rmdir(root) == 0, "temporary directory is removed");
    return 0;
}
