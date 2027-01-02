#include "adamz/storage/posix_safe_file_ops.h"

#include <cassert>
#include <cstdlib>
#include <fcntl.h>
#include <iterator>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace adamz::storage;

namespace {
std::string MakeTempDir() {
    const char* tmpdir = std::getenv("TMPDIR");
    std::string base = tmpdir && *tmpdir ? tmpdir : "/tmp";
    std::string tmpl = base + "/adamz-safe-ops-XXXXXX";
    std::vector<char> buf(tmpl.begin(), tmpl.end());
    buf.push_back('\0');
    char* created = mkdtemp(buf.data());
    assert(created != nullptr);
    return std::string(created);
}
void WriteFile(const std::string& path, const std::string& data) {
    std::ofstream out(path, std::ios::binary);
    assert(out.is_open());
    out << data;
}
std::string ReadFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}
}

int main() {
    const std::string dir = MakeTempDir();
    const std::string source = dir + "/alpha.txt";
    const std::string destination = dir + "/copy.txt";
    WriteFile(source, "protected data");
    const int dfd = open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    assert(dfd >= 0);

    auto unconfirmed_copy = SafeCopyFileAt(
        dfd, "alpha.txt", dfd, "copy.txt", false);
    assert(!unconfirmed_copy.ok());
    assert(unconfirmed_copy.error().code == adamz::core::ErrorCode::kAuthorizationRequired);

    auto confirmed_copy = SafeCopyFileAt(
        dfd, "alpha.txt", dfd, "copy.txt", true);
    assert(!confirmed_copy.ok());
    assert(confirmed_copy.error().code == adamz::core::ErrorCode::kUnsupportedCapability);
    assert(access(destination.c_str(), F_OK) != 0);
    assert(ReadFile(source) == "protected data");

    auto confirmed_move = SafeMoveFileAt(
        dfd, "alpha.txt", dfd, "moved.txt", true);
    assert(!confirmed_move.ok());
    assert(confirmed_move.error().code == adamz::core::ErrorCode::kUnsupportedCapability);
    assert(access(source.c_str(), F_OK) == 0);
    assert(access((dir + "/moved.txt").c_str(), F_OK) != 0);

    auto confirmed_delete = SafeDeleteFileAt(dfd, "alpha.txt", true);
    assert(!confirmed_delete.ok());
    assert(confirmed_delete.error().code == adamz::core::ErrorCode::kUnsupportedCapability);
    assert(ReadFile(source) == "protected data");

    close(dfd);
    unlink(source.c_str());
    rmdir(dir.c_str());
    return 0;
}
