#pragma once

#include <cstdint>
#include <string>

#include "adamz/core/types.h"

namespace adamz::storage {

constexpr std::uint64_t kMaxSafeFileCopyBytes = 512ULL * 1024ULL * 1024ULL;  // 512 MiB cap.

// Fail-closed mutation boundary. These entry points intentionally perform no
// filesystem writes: a caller-controlled boolean is not trusted authorization.
// Re-enable only after a one-time, exact-scope Core AuthorizationRegistry gate
// and trusted local-presence provider are wired into this API.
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
