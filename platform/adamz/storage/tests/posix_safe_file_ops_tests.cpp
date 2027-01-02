#include "adamz/storage/posix_safe_file_ops.h"

#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace adamz::storage;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

std::string MakeTempDir() {
    const char* tmpdir = std::getenv("TMPDIR");
    std::string base = tmpdir && *tmpdir ? tmpdir : "/tmp";
    std::string tmpl = base + "/adamz-safe-ops-XXXXXX";
    std::vector<char> buf(tmpl.begin(), tmpl.end());
    buf.push_back('\0');
    char* created = mkdtemp(buf.data());
    Check(created != nullptr, "mkdtemp succeeded");
    return std::string(created);
}

void WriteFile(const std::string& path, const std::string& data) {
    std::ofstream out(path, std::ios::binary);
    Check(out.is_open(), "write fixture");
    out << data;
}

std::string ReadFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

}  // namespace

int main() {
    const std::string dir = MakeTempDir();
    const std::string sub = dir + "/subdir";
    Check(mkdir(sub.c_str(), 0700) == 0, "mkdir subdir");

    const std::string src_path = dir + "/alpha.txt";
    const std::string sym_path = dir + "/sym.txt";
    WriteFile(src_path, "hello recovery");
    Check(symlink(src_path.c_str(), sym_path.c_str()) == 0, "symlink created");

    const int dfd = open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    Check(dfd >= 0, "open dir fd");

    // Confirmation & traversal guards.
    Check(!SafeCopyFileAt(dfd, "alpha.txt", dfd, "copy.txt", false).ok(),
          "unconfirmed copy refused");
    Check(!SafeCopyFileAt(dfd, "../escape", dfd, "copy.txt", true).ok(),
          "traversal source rejected");
    Check(!SafeCopyFileAt(dfd, "sym.txt", dfd, "copy.txt", true).ok(),
          "symlink source rejected");
    Check(!SafeCopyFileAt(dfd, "subdir", dfd, "copy.txt", true).ok(),
          "directory source rejected");

    // Hard-linked source must be rejected (FS-HARDLINK-001) when host allows linkat().
    const std::string hard_path = dir + "/hard.txt";
    if (linkat(dfd, "alpha.txt", dfd, "hard.txt", 0) == 0) {
        Check(!SafeCopyFileAt(dfd, "hard.txt", dfd, "hard_copy.txt", true).ok(),
              "hard-linked source rejected");
        unlink(hard_path.c_str());
    }

    // Safe copy works and refuses overwrite by default.
    auto copied = SafeCopyFileAt(dfd, "alpha.txt", dfd, "copy.txt", true);
    Check(copied.ok() && copied.value() == 14, "copied exact byte count");
    Check(ReadFile(dir + "/copy.txt") == "hello recovery", "copied content matches");
    Check(!SafeCopyFileAt(dfd, "alpha.txt", dfd, "copy.txt", true, false).ok(),
          "overwrite refused when disabled");
    auto overwrite = SafeCopyFileAt(dfd, "alpha.txt", dfd, "copy.txt", true, true);
    Check(!overwrite.ok(), "overwrite disabled until race-safe replacement exists");

    // Safe copy enforces max_bytes cap.
    Check(!SafeCopyFileAt(dfd, "alpha.txt", dfd, "tiny.txt", true, false, 4).ok(),
          "oversized copy rejected");

    // Safe move.
    Check(!SafeMoveFileAt(dfd, "sym.txt", dfd, "moved.txt", true).ok(),
          "symlink move refused");
    WriteFile(dir + "/occupied.txt", "keep");
    Check(!SafeMoveFileAt(dfd, "alpha.txt", dfd, "occupied.txt", true, false).ok(),
          "move refuses an existing destination without replacing it");
    Check(ReadFile(dir + "/occupied.txt") == "keep", "existing move destination preserved");
    Check(SafeMoveFileAt(dfd, "copy.txt", dfd, "moved.txt", true).ok(),
          "regular file moved");
    Check(ReadFile(dir + "/moved.txt") == "hello recovery", "moved content preserved");

    // Safe delete refuses symlink, directory, and unconfirmed requests.
    Check(!SafeDeleteFileAt(dfd, "moved.txt", false).ok(), "unconfirmed delete refused");
    Check(!SafeDeleteFileAt(dfd, "sym.txt", true).ok(), "symlink delete refused");
    Check(!SafeDeleteFileAt(dfd, "subdir", true).ok(), "directory delete refused");
    Check(SafeDeleteFileAt(dfd, "moved.txt", true).ok(), "regular file deleted");

    close(dfd);
    unlink(sym_path.c_str());
    unlink((dir + "/occupied.txt").c_str());
    unlink(src_path.c_str());
    rmdir(sub.c_str());
    rmdir(dir.c_str());

    std::cout << "All posix safe file ops tests passed\n";
    return 0;
}
