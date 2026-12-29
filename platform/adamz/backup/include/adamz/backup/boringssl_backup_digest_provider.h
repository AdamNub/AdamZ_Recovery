#pragma once

#include "adamz/backup/streaming_backup_service.h"

namespace adamz::backup {

// Production Android recovery SHA-256 provider backed by BoringSSL EVP.
class BoringSslBackupDigestProvider final : public IBackupDigestProvider {
public:
    core::Result<std::unique_ptr<IBackupDigestSession>> CreateSha256() override;
};

}  // namespace adamz::backup
