#pragma once

#include "adamz/backup/posix_backup_archive_store.h"

namespace adamz::backup {

// Generates unpredictable filesystem-safe archive tokens with BoringSSL RAND_bytes.
class BoringSslBackupArchiveTokenProvider final : public IBackupArchiveTokenProvider {
public:
    core::Result<std::string> GenerateToken() override;
};

}  // namespace adamz::backup
