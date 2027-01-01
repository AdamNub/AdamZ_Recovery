#include "adamz/backup/registered_backup_mount_lifecycle.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <stdexcept>
#include <thread>
#include <utility>

using namespace adamz::backup;
using namespace adamz::storage;
namespace core = adamz::core;

namespace {
void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::abort();
    }
}
class FixtureMountIdentityVerifier final
    : public IStorageMountIdentityVerifier {
public:
    core::Result<bool> Verify(
        int directory_fd, const StorageMountIdentity& identity) const override {
        struct stat info {};
        if (fstat(directory_fd, &info) != 0)
            return core::Result<bool>::Failure(
                {core::ErrorCode::kIoFailure, "fixture fstat failed", {}, false, false});
        return core::Result<bool>::Success(
            identity.filesystem_identity == "fixture-filesystem-id" &&
            identity.root_device_id == static_cast<std::uint64_t>(info.st_dev) &&
            identity.root_inode_id == static_cast<std::uint64_t>(info.st_ino) &&
            identity.stable_across_restart);
    }
};

class VerifiedSource final : public IBackupVerifiedMountSource {
public:
    explicit VerifiedSource(std::string root) : root_(std::move(root)) {}
    core::Result<VerifiedBackupMount> AcquireVerifiedMount(
        const std::string& mount_point) override {
        if (mount_point != "/test/mount")
            return core::Result<VerifiedBackupMount>::Failure(
                {core::ErrorCode::kTargetNotFound, "not a backup mount", {}, false, false});
        const int fd = open(root_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0) return core::Result<VerifiedBackupMount>::Failure(
            {core::ErrorCode::kIoFailure, "open test root failed", {}, false, false});
        // Fixture evidence exercises verifier plumbing only; it is not
        // production filesystem-identity qualification.
        struct stat info {};
        if (fstat(fd, &info) != 0) {
            close(fd);
            return core::Result<VerifiedBackupMount>::Failure(
                {core::ErrorCode::kIoFailure, "fixture fstat failed", {}, false, false});
        }
        return core::Result<VerifiedBackupMount>::Success(
            {{"test.provider", "opaque-volume"}, fd,
             invalid_generation ? 0 : generation,
             {identity_valid ? "fixture-filesystem-id" : "wrong-filesystem-id",
              static_cast<std::uint64_t>(info.st_dev),
              static_cast<std::uint64_t>(info.st_ino), true}});
    }
    core::Result<bool> QuiesceVerifiedMount(
        const std::string& mount_point, const StorageLocation& location,
        std::uint64_t mount_generation, std::chrono::milliseconds timeout) override {
        if (timeout <= std::chrono::milliseconds::zero() ||
            mount_point != "/test/mount" || location.opaque_location_id != "opaque-volume" ||
            (mount_generation != generation && mount_generation != 0))
            return core::Result<bool>::Failure(
                {core::ErrorCode::kPreconditionFailed, "mount identity mismatch", {}, false, false});
        ++quiesce_calls;
        if (throw_on_quiesce)
            throw std::runtime_error("fixture source quiescence exception");
        return core::Result<bool>::Success(quiesce_succeeds);
    }
    std::string root_;
    std::uint64_t generation{1};
    int quiesce_calls{0};
    bool quiesce_succeeds{true};
    bool throw_on_quiesce{false};
    bool identity_valid{true};
    bool invalid_generation{false};
};
}  // namespace

int main() {
    char root_template[] = "/tmp/adamz-verified-mount-XXXXXX";
    char* root = mkdtemp(root_template);
    if (root == nullptr) return 1;

    FixtureMountIdentityVerifier identity_verifier;
    RegisteredStorageDirectoryProvider directories(&identity_verifier);
    RegisteredBackupArchiveLocationProvider archives(directories);
    VerifiedSource source(root);
    RegisteredBackupMountLifecycle lifecycle(source, directories, archives);

    Check(!lifecycle.RegisterVerifiedMount("/unknown").ok(),
          "unrecognized mount is not registered");
    Check(!lifecycle.RegisterVerifiedMount("/test/../mount").ok() &&
          !lifecycle.RegisterVerifiedMount("/test//mount").ok() &&
          !lifecycle.RegisterVerifiedMount("/test/mount/").ok(),
          "non-canonical mount paths are rejected before consulting the device source");
    source.identity_valid = false;
    const int quiesce_before_rejected_identity = source.quiesce_calls;
    Check(!lifecycle.RegisterVerifiedMount("/test/mount").ok() &&
          source.quiesce_calls == quiesce_before_rejected_identity + 1,
          "identity-verifier rejection still drains source operations reopened during acquisition");

    // If source quiescence also fails after broker registration is rejected,
    // retain a source-only lifecycle record so unmount can retry safely.
    std::string source_only_destination;
    source.quiesce_succeeds = false;
    auto pending_source_only = lifecycle.RegisterVerifiedMount("/test/mount");
    Check(!pending_source_only.ok() &&
          pending_source_only.error().code == core::ErrorCode::kRecoveryRequired,
          "failed source-only rollback is reported as recovery-required");
    Check(!lifecycle.PrepareUnmount("/test/mount", &source_only_destination).ok(),
          "source-only pending registration remains pinned while quiescence fails");
    source.quiesce_succeeds = true;
    Check(lifecycle.PrepareUnmount("/test/mount", &source_only_destination).ok() &&
          source_only_destination.empty(),
          "source-only pending registration retries source quiescence without a broker reference");
    Check(lifecycle.QuiesceMount("/test/mount", source_only_destination).ok() &&
          lifecycle.ReleaseMount("/test/mount", source_only_destination).ok(),
          "source-only pending registration is released after source drain without broker operations");

    source.identity_valid = true;
    source.invalid_generation = true;
    const int quiesce_before_invalid_generation = source.quiesce_calls;
    auto invalid_generation = lifecycle.RegisterVerifiedMount("/test/mount");
    Check(!invalid_generation.ok() &&
          invalid_generation.error().code == core::ErrorCode::kInvalidArgument &&
          source.quiesce_calls == quiesce_before_invalid_generation + 1,
          "invalid acquired generation is quiesced before its lifecycle record is discarded");
    source.invalid_generation = false;

    auto destination = lifecycle.RegisterVerifiedMount("/test/mount");
    Check(destination.ok(), "verified mount is registered and receives opaque reference");
    auto source_directory = directories.OpenLocationDirectory(
        {"test.provider", "opaque-volume"});
    Check(source_directory.ok() &&
          source_directory.value().mount_identity.filesystem_identity ==
              "fixture-filesystem-id" &&
          source_directory.value().mount_identity.root_device_id != 0 &&
          source_directory.value().mount_identity.root_inode_id != 0 &&
          source_directory.value().mount_identity.stable_across_restart,
          "verified mount identity evidence is carried through the lifecycle and broker");
    close(source_directory.value().fd);
    source_directory.value().lifetime.reset();
    Check(!lifecycle.RegisterVerifiedMount("/test/mount").ok(),
          "duplicate mount registration is rejected");

    auto opened = archives.OpenDestinationDirectory(destination.value());
    Check(opened.ok(), "generation-bound destination resolves through registered broker");
    close(opened.value());

    Check(!lifecycle.ReleaseMount("/test/mount", destination.value()).ok(),
          "mount cannot be released before operation quiescence");
    std::string prepared_destination;
    source.quiesce_succeeds = false;
    Check(!lifecycle.PrepareUnmount("/test/mount", &prepared_destination).ok(),
          "failed operation drain prevents mount release");
    Check(!lifecycle.ReleaseMount("/test/mount", destination.value()).ok(),
          "failed quiescence keeps trusted registration pinned");

    source.quiesce_succeeds = true;
    source.throw_on_quiesce = true;
    auto thrown_quiesce = lifecycle.PrepareUnmount("/test/mount", &prepared_destination);
    Check(!thrown_quiesce.ok() &&
          thrown_quiesce.error().code == core::ErrorCode::kInternalError,
          "source quiescence exceptions are converted to typed failures");
    Check(!lifecycle.ReleaseMount("/test/mount", destination.value()).ok(),
          "a thrown source quiescence keeps the registration pinned");
    source.throw_on_quiesce = false;
    Check(lifecycle.PrepareUnmount("/test/mount", &prepared_destination).ok() &&
          prepared_destination == destination.value(),
          "source operations are quiesced before archive cleanup after retry");
    auto leased = archives.OpenDestinationDirectoryHandle(destination.value());
    Check(leased.ok(), "archive directory handle retains a broker operation lease");
    close(leased.value().fd);
    std::atomic<bool> drain_started{false};
    std::atomic<bool> drain_finished{false};
    bool drain_ok = false;
    std::thread drain([&] {
        drain_started.store(true);
        auto result = lifecycle.QuiesceMount("/test/mount", destination.value());
        drain_ok = result.ok() && result.value();
        drain_finished.store(true);
    });
    while (!drain_started.load()) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    Check(!drain_finished.load(),
          "broker quiescence waits for outstanding archive directory leases");
    Check(!archives.OpenDestinationDirectoryHandle(destination.value()).ok(),
          "broker rejects new archive opens after quiescence begins");
    leased.value().lifetime.reset();
    drain.join();
    Check(drain_ok && drain_finished.load(),
          "broker drain completes after the last descriptor lease is released");
    Check(lifecycle.ReleaseMount("/test/mount", destination.value()).ok(),
          "broker-quiesced mount unregisters from trusted storage broker");
    Check(!archives.OpenDestinationDirectory(destination.value()).ok(),
          "released destination reference no longer resolves");

    source.generation = 2;
    auto remounted = lifecycle.RegisterVerifiedMount("/test/mount");
    Check(remounted.ok() && remounted.value() != destination.value(),
          "remount receives a fresh generation-bound destination reference");
    Check(!archives.OpenDestinationDirectory(destination.value()).ok(),
          "old generation remains invalid after remount");
    Check(lifecycle.PrepareUnmount("/test/mount", &prepared_destination).ok() &&
          lifecycle.QuiesceMount("/test/mount", remounted.value()).ok(),
          "second mount source and broker can be quiesced");
    Check(lifecycle.ReleaseMount("/test/mount", remounted.value()).ok(),
          "second mount registration is released");

    Check(rmdir(root) == 0, "temporary mount root is removed");
    std::cout << "Registered backup mount lifecycle tests passed\\n";
    return 0;
}
