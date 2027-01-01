#pragma once

#include <cstdint>
#include <string>

#include "adamz/core/types.h"

namespace adamz::storage {

constexpr std::uint64_t kMaxSafeFileCopyBytes = 512ULL * 1024ULL * 1024ULL;  // 512 MiB cap.

// Safe, descriptor-relative POSIX file mutation primitives for a trusted
// recovery file-manager backend.
// - Never follows symlinks (uses O_NOFOLLOW on source and AT_SYMLINK_NOFOLLOW checks).
// - Operates only on direct regular-file children inside already-open directory fds.
// - Copies publish a synced staging inode with atomic no-replace linkat semantics.
// - Move/delete require renameat2(RENAME_NOREPLACE), verify inode identity, and fail closed
//   when that kernel primitive is unavailable. Explicit overwrite is currently unsupported.
// - Refuses unconfirmed operations, traversal names, directories, and special files.
core::Result<std::uint64_t> SafeCopyFileAt(int src_dir_fd,
                                           const std::string& src_name,
                                           int dst_dir_fd,
                                           const std::string& dst_name,
                                           bool user_confirmed,
                                           bool allow_overwrite = false,
                                           std::uint64_t max_bytes = kMaxSafeFileCopyBytes);

core::Result<bool> SafeMoveFileAt(int src_dir_fd,
                                  const std::string& src_name,
                                  int dst_dir_fd,
                                  const std::string& dst_name,
                                  bool user_confirmed,
                                  bool allow_overwrite = false);

core::Result<bool> SafeDeleteFileAt(int dir_fd,
                                    const std::string& entry_name,
                                    bool user_confirmed);

}  // namespace adamz::storage
