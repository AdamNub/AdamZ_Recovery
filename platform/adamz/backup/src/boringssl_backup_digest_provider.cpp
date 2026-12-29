#include "adamz/backup/boringssl_backup_digest_provider.h"

#include <openssl/evp.h>

#include <array>
#include <iomanip>
#include <memory>
#include <sstream>
#include <utility>

namespace adamz::backup {
namespace {
core::Error CryptoError(const std::string& message) {
    return {core::ErrorCode::kIntegrityFailure, message,
            "boringssl-backup-digest", false, false};
}

class BoringSslBackupDigestSession final : public IBackupDigestSession {
public:
    explicit BoringSslBackupDigestSession(EVP_MD_CTX* context) : context_(context) {}
    ~BoringSslBackupDigestSession() override {
        if (context_ != nullptr) EVP_MD_CTX_free(context_);
    }

    core::Result<bool> Update(const std::vector<std::uint8_t>& bytes) override {
        if (context_ == nullptr || finished_) {
            return core::Result<bool>::Failure(
                CryptoError("SHA-256 session is not active."));
        }
        const std::uint8_t empty = 0;
        const auto* data = bytes.empty() ? &empty : bytes.data();
        if (EVP_DigestUpdate(context_, data, bytes.size()) != 1) {
            return core::Result<bool>::Failure(
                CryptoError("BoringSSL SHA-256 update failed."));
        }
        return core::Result<bool>::Success(true);
    }

    core::Result<std::string> Finish() override {
        if (context_ == nullptr || finished_) {
            return core::Result<std::string>::Failure(
                CryptoError("SHA-256 session has already been finalized."));
        }
        std::array<unsigned char, 32> digest{};
        unsigned int length = 0;
        if (EVP_DigestFinal_ex(context_, digest.data(), &length) != 1 ||
            length != digest.size()) {
            return core::Result<std::string>::Failure(
                CryptoError("BoringSSL SHA-256 finalization failed."));
        }
        finished_ = true;
        std::ostringstream output;
        output << std::hex << std::setfill('0');
        for (const auto byte : digest) {
            output << std::setw(2) << static_cast<unsigned int>(byte);
        }
        return core::Result<std::string>::Success(output.str());
    }

private:
    EVP_MD_CTX* context_{nullptr};
    bool finished_{false};
};
}  // namespace

core::Result<std::unique_ptr<IBackupDigestSession>>
BoringSslBackupDigestProvider::CreateSha256() {
    EVP_MD_CTX* context = EVP_MD_CTX_new();
    if (context == nullptr) {
        return core::Result<std::unique_ptr<IBackupDigestSession>>::Failure(
            CryptoError("Unable to allocate BoringSSL digest context."));
    }
    if (EVP_DigestInit_ex(context, EVP_sha256(), nullptr) != 1) {
        EVP_MD_CTX_free(context);
        return core::Result<std::unique_ptr<IBackupDigestSession>>::Failure(
            CryptoError("Unable to initialize BoringSSL SHA-256."));
    }
    std::unique_ptr<IBackupDigestSession> session(
        new BoringSslBackupDigestSession(context));
    return core::Result<std::unique_ptr<IBackupDigestSession>>::Success(
        std::move(session));
}

}  // namespace adamz::backup
