#include "adamz/storage/posix_safe_file_ops.h"

namespace adamz::storage {
namespace {
core::Error MutationDisabled() {
    return {core::ErrorCode::kUnsupportedCapability,
            "File mutation is disabled until trusted Core approval is integrated.",
            "posix-safe-file-ops", false, false};
}
core::Error ConfirmationRequired() {
    return {core::ErrorCode::kAuthorizationRequired,
            "A caller-controlled confirmation boolean is not trusted authorization.",
            "posix-safe-file-ops", false, false};
}
}  // namespace

core::Result<std::uint64_t> SafeCopyFileAt(
    int src_dir_fd, const std::string& src_name,
    int dst_dir_fd, const std::string& dst_name,
    bool user_confirmed, bool allow_overwrite, std::uint64_t max_bytes) {
    (void)src_dir_fd;
    (void)src_name;
    (void)dst_dir_fd;
    (void)dst_name;
    (void)allow_overwrite;
    (void)max_bytes;
    return core::Result<std::uint64_t>::Failure(
        user_confirmed ? MutationDisabled() : ConfirmationRequired());
}

core::Result<bool> SafeMoveFileAt(
    int src_dir_fd, const std::string& src_name,
    int dst_dir_fd, const std::string& dst_name,
    bool user_confirmed, bool allow_overwrite) {
    (void)src_dir_fd;
    (void)src_name;
    (void)dst_dir_fd;
    (void)dst_name;
    (void)allow_overwrite;
    return core::Result<bool>::Failure(
        user_confirmed ? MutationDisabled() : ConfirmationRequired());
}

core::Result<bool> SafeDeleteFileAt(
    int dir_fd, const std::string& entry_name, bool user_confirmed) {
    (void)dir_fd;
    (void)entry_name;
    return core::Result<bool>::Failure(
        user_confirmed ? MutationDisabled() : ConfirmationRequired());
}

}  // namespace adamz::storage
