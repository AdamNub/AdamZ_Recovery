#include "adamz/storage/posix_read_only_storage_provider.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <string>
#include <iostream>
#include <utility>
#include <stdexcept>
#include <condition_variable>
#include <mutex>
#include <thread>

using namespace adamz::storage;

namespace {
class DirectoryProvider final : public IStorageDirectoryProvider {
public:
    explicit DirectoryProvider(std::string root) : root_(std::move(root)) {}
    adamz::core::Result<StorageDirectoryHandle> OpenLocationDirectory(
        const StorageLocation& location) override {
        if (throw_on_open_) throw std::runtime_error("fixture directory provider exception");
        if (location.opaque_location_id != "location:one") {
            return adamz::core::Result<StorageDirectoryHandle>::Failure(
                {adamz::core::ErrorCode::kTargetNotFound, "unknown location", {}, false, false});
        }
        const int fd = open(root_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd < 0) return adamz::core::Result<StorageDirectoryHandle>::Failure(
            {adamz::core::ErrorCode::kIoFailure, "open failed", {}, true, false});
        return adamz::core::Result<StorageDirectoryHandle>::Success({fd, generation_});
    }
    void ChangeGeneration() { ++generation_; }
    void SetThrowOnOpen(bool value) { throw_on_open_ = value; }
private:
    std::string root_;
    std::uint64_t generation_{1};
    bool throw_on_open_{false};
};
class Tokens final : public IStorageOpaqueTokenProvider {
public:
    adamz::core::Result<std::string> GenerateToken() override {
        if (fail_next_) {
            fail_next_ = false;
            return adamz::core::Result<std::string>::Failure(
                {adamz::core::ErrorCode::kIoFailure,
                 "injected token failure", {}, false, false});
        }
        return adamz::core::Result<std::string>::Success("token-" + std::to_string(++next_));
    }
    void FailNext() { fail_next_ = true; }
private:
    int next_{0};
    bool fail_next_{false};
};
class ThrowingTokens final : public IStorageOpaqueTokenProvider {
public:
    adamz::core::Result<std::string> GenerateToken() override {
        throw std::runtime_error("fixture token provider exception");
    }
};
class BlockingTokens final : public IStorageOpaqueTokenProvider {
public:
    adamz::core::Result<std::string> GenerateToken() override {
        std::unique_lock<std::mutex> lock(mutex_);
        if (block_next_) {
            block_next_ = false;
            entered_ = true;
            condition_.notify_all();
            condition_.wait(lock, [&] { return released_; });
        }
        return adamz::core::Result<std::string>::Success(
            "blocked-token-" + std::to_string(++next_));
    }
    void BlockNext() {
        std::lock_guard<std::mutex> lock(mutex_);
        block_next_ = true;
        entered_ = false;
        released_ = false;
    }
    void WaitUntilBlocked() {
        std::unique_lock<std::mutex> lock(mutex_);
        condition_.wait(lock, [&] { return entered_; });
    }
    void Release() {
        std::lock_guard<std::mutex> lock(mutex_);
        released_ = true;
        condition_.notify_all();
    }
private:
    std::mutex mutex_;
    std::condition_variable condition_;
    int next_{0};
    bool block_next_{false};
    bool entered_{false};
    bool released_{false};
};
void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << std::endl;
        std::abort();
    }
}
}  // namespace

int main() {
    char root[] = "/tmp/adamz-storage-provider-XXXXXX";
    char* created = mkdtemp(root);
    if (created == nullptr) return 1;
    const std::string path(created);
    {
        std::ofstream file(path + "/alpha.txt");
        file << "read-only";
    }
    if (mkdir((path + "/folder").c_str(), 0700) != 0) return 2;
    if (symlink("alpha.txt", (path + "/link").c_str()) != 0) return 3;

    PosixStorageOpaqueTokenProvider system_tokens;
    auto random_token = system_tokens.GenerateToken();
    Check(random_token.ok() && random_token.value().size() == 32,
          "POSIX token provider returns a 128-bit CSPRNG token");

    DirectoryProvider directories(path);
    Tokens tokens;
    PosixReadOnlyStorageProvider provider(
        "posix-ro", directories, tokens, {1, 64, 32});
    const StorageLocation location{"posix-ro", "location:one"};
    auto first = provider.List(location);
    Check(first.ok() && first.value().entries.size() == 1 &&
          !first.value().next_page_token.empty(),
          "first bounded page is returned with continuation token");

    ThrowingTokens throwing_tokens;
    PosixReadOnlyStorageProvider throwing_provider(
        "posix-ro", directories, throwing_tokens, {1, 64, 32});
    auto token_exception = throwing_provider.List(location);
    Check(!token_exception.ok() &&
          token_exception.error().code == adamz::core::ErrorCode::kInternalError,
          "exceptions from opaque token providers become typed failures");
    // Hold a continuation request after token validation and during token
    // generation. A concurrent first-page refresh must invalidate that token;
    // the delayed request must not publish stale entry/page references.
    BlockingTokens blocking_tokens;
    PosixReadOnlyStorageProvider concurrent_provider(
        "posix-ro", directories, blocking_tokens, {1, 64, 32});
    auto concurrent_first = concurrent_provider.List(location);
    Check(concurrent_first.ok() && !concurrent_first.value().next_page_token.empty(),
          "concurrency fixture obtains a continuation token");
    blocking_tokens.BlockNext();
    adamz::core::Result<StoragePage> delayed_page =
        adamz::core::Result<StoragePage>::Failure(
            {adamz::core::ErrorCode::kInternalError, "thread did not run", {}, false, false});
    std::thread delayed_request([&] {
        delayed_page = concurrent_provider.List(
            location, concurrent_first.value().next_page_token);
    });
    blocking_tokens.WaitUntilBlocked();
    auto concurrent_refresh = concurrent_provider.List(location);
    Check(concurrent_refresh.ok(), "concurrent first-page refresh succeeds");
    blocking_tokens.Release();
    delayed_request.join();
    Check(!delayed_page.ok() &&
          delayed_page.error().code == adamz::core::ErrorCode::kPreconditionFailed,
          "continuation request cannot publish after a concurrent refresh invalidates its token");

    auto first_stat = provider.Stat(location, first.value().entries.front().opaque_entry_id);
    Check(first_stat.ok() && !first_stat.value().writable &&
          first_stat.value().readable,
          "opaque entry token resolves to read-only metadata");

    auto content = provider.Read(
        location, first.value().entries.front().opaque_entry_id, 0, 9);
    Check(content.ok() && std::string(content.value().begin(), content.value().end()) ==
          "read-only", "bounded content read returns the requested file bytes");
    auto tail = provider.Read(
        location, first.value().entries.front().opaque_entry_id, 5, 4);
    Check(tail.ok() && std::string(tail.value().begin(), tail.value().end()) == "only",
          "content reads support bounded offsets");
    auto oversized = provider.Read(
        location, first.value().entries.front().opaque_entry_id, 0, 1024U * 1024U + 1U);
    Check(!oversized.ok(), "content reads reject requests larger than one MiB");


    tokens.FailNext();
    auto failed_refresh = provider.List(location);
    Check(!failed_refresh.ok(),
          "failed refresh does not publish an incomplete replacement page");
    auto second = provider.List(location, first.value().next_page_token);
    Check(second.ok() && second.value().entries.size() == 1 &&
          second.value().next_page_token.empty(),
          "previous pagination remains usable after a failed refresh");
    Check(first.value().entries.front().display_name !=
          second.value().entries.front().display_name,
          "pagination does not repeat entries");
    auto directory_read = provider.Read(
        location, second.value().entries.front().opaque_entry_id, 0, 1);
    Check(!directory_read.ok(), "directories cannot be opened as file content");
    auto directory_stat = provider.Stat(location, second.value().entries.front().opaque_entry_id);
    Check(directory_stat.ok() && directory_stat.value().directory &&
          !directory_stat.value().readable,
          "directory metadata never advertises file-content readability");

    directories.SetThrowOnOpen(true);
    auto stat_provider_exception = provider.Stat(
        location, first.value().entries.front().opaque_entry_id);
    auto read_provider_exception = provider.Read(
        location, first.value().entries.front().opaque_entry_id, 0, 4);
    Check(!stat_provider_exception.ok() &&
          stat_provider_exception.error().code == adamz::core::ErrorCode::kInternalError &&
          !read_provider_exception.ok() &&
          read_provider_exception.error().code == adamz::core::ErrorCode::kInternalError,
          "directory provider exceptions become typed failures in Stat and Read");
    directories.SetThrowOnOpen(false);


    const std::string original_path = path + "/alpha.txt";
    const std::string replacement_path = path + "/alpha.old";
    Check(rename(original_path.c_str(), replacement_path.c_str()) == 0,
          "move original file aside for replacement test");
    {
        std::ofstream replacement(original_path);
        replacement << "replacement";
    }
    auto replaced_stat = provider.Stat(
        location, first.value().entries.front().opaque_entry_id);
    auto replaced_read = provider.Read(
        location, first.value().entries.front().opaque_entry_id, 0, 4);
    Check(!replaced_stat.ok() && !replaced_read.ok(),
          "opaque entry references reject same-name file replacement");
    Check(unlink(original_path.c_str()) == 0, "remove replacement file");
    Check(rename(replacement_path.c_str(), original_path.c_str()) == 0,
          "restore original file after replacement test");

    auto cross_location = provider.Stat(
        {"posix-ro", "location:other"}, first.value().entries.front().opaque_entry_id);
    Check(!cross_location.ok(), "entry tokens cannot cross storage locations");
    auto cross_page = provider.List(
        {"posix-ro", "location:other"}, first.value().next_page_token);
    Check(!cross_page.ok(), "page tokens cannot cross storage locations");

    directories.ChangeGeneration();
    auto stale_entry = provider.Stat(
        location, first.value().entries.front().opaque_entry_id);
    auto stale_page = provider.List(location, first.value().next_page_token);
    Check(!stale_entry.ok() && !stale_page.ok(),
          "entry and page tokens are invalidated when the mount generation changes");
    auto refreshed = provider.List(location);
    Check(refreshed.ok() && refreshed.value().entries.size() == 1,
          "a fresh mount generation can be enumerated with new opaque references");
    auto old_entry_after_refresh = provider.Stat(
        location, first.value().entries.front().opaque_entry_id);
    Check(!old_entry_after_refresh.ok(),
          "starting a fresh listing invalidates previous opaque entry references");

    auto copy = provider.Copy(location, first.value().entries.front().opaque_entry_id,
                              location, "copy.txt", "approval:1");
    auto remove = provider.Delete(location, first.value().entries.front().opaque_entry_id,
                                  "approval:2");
    Check(!copy.ok() && !remove.ok(),
          "copy and delete remain denied by the read-only provider");

    Check(unlink((path + "/link").c_str()) == 0, "remove test symlink");
    Check(unlink((path + "/alpha.txt").c_str()) == 0, "remove test file");
    Check(rmdir((path + "/folder").c_str()) == 0, "remove test directory");
    Check(rmdir(path.c_str()) == 0, "remove test root");
    return 0;
}
