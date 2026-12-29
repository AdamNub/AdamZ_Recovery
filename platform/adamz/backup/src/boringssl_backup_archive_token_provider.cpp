#include "adamz/backup/boringssl_backup_archive_token_provider.h"

#include <openssl/rand.h>

#include <array>
#include <iomanip>
#include <sstream>

namespace adamz::backup {

core::Result<std::string> BoringSslBackupArchiveTokenProvider::GenerateToken() {
    std::array<unsigned char, 16> random{};
    if (RAND_bytes(random.data(), static_cast<int>(random.size())) != 1) {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kInternalError,
             "BoringSSL secure random generation failed.",
             "backup-token-provider", false, false});
    }
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    for (const auto byte : random) {
        output << std::setw(2) << static_cast<unsigned int>(byte);
    }
    return core::Result<std::string>::Success(output.str());
}

}  // namespace adamz::backup
