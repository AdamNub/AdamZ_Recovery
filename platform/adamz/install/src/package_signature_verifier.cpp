#include "adamz/install/package_signature_verifier.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace adamz::install {
namespace {
constexpr std::uint32_t kPackageChunkBytes = 1024U * 1024U;
constexpr std::uint64_t kMaximumPackageBytes = 8ULL * 1024ULL * 1024ULL * 1024ULL;

core::Error Invalid(const std::string& message) {
    return {core::ErrorCode::kInvalidArgument, message,
            "package-signature-verifier", false, false};
}
core::Error Denied(const std::string& message) {
    return {core::ErrorCode::kSignatureInvalid, message,
            "package-signature-verifier", false, false};
}

bool IsHexDigest(const std::string& value) {
    return value.size() == 64 &&
        std::all_of(value.begin(), value.end(), [](unsigned char c) {
            return (c >= '0' && c <= '9') ||
                   (c >= 'a' && c <= 'f') ||
                   (c >= 'A' && c <= 'F');
        });
}

bool IsSafeKeyId(const std::string& value) {
    if (value.empty() || value.size() > 128) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
    });
}

std::vector<std::uint8_t> CanonicalMessage(
    const std::string& key_id, const std::string& digest) {
    const std::string message =
        "Adamz Recovery package signature v1\n" + key_id + "\n" + digest + "\n";
    return std::vector<std::uint8_t>(message.begin(), message.end());
}
}  // namespace

core::Result<PackageSignatureEvidence> PinnedPackageSignatureVerifier::Verify(
    const std::string& package_reference, const std::string& package_sha256,
    const std::string& signature_reference) {
    if (package_reference.empty() || package_reference.size() > 512 ||
        signature_reference.empty() || signature_reference.size() > 512 ||
        !IsHexDigest(package_sha256)) {
        return core::Result<PackageSignatureEvidence>::Failure(
            Invalid("Package references or expected SHA-256 digest are invalid."));
    }

    auto envelope = reader_.ReadSignature(signature_reference);
    if (!envelope.ok()) {
        return core::Result<PackageSignatureEvidence>::Failure(envelope.error());
    }
    if (!IsSafeKeyId(envelope.value().key_id) ||
        envelope.value().signed_digest != package_sha256 ||
        envelope.value().signature.size() != 64) {
        return core::Result<PackageSignatureEvidence>::Failure(
            Denied("Package signature envelope is malformed or signs a different digest."));
    }

    auto trusted = trust_store_.FindKey(envelope.value().key_id);
    if (!trusted.ok()) {
        return core::Result<PackageSignatureEvidence>::Failure(trusted.error());
    }
    if (trusted.value().revoked ||
        trusted.value().key_id != envelope.value().key_id ||
        trusted.value().ed25519_public_key.size() != 32) {
        return core::Result<PackageSignatureEvidence>::Failure(
            Denied("Package signing key is revoked, malformed, or mismatched."));
    }

    auto digest_result = digests_.CreateSha256();
    if (!digest_result.ok()) {
        return core::Result<PackageSignatureEvidence>::Failure(digest_result.error());
    }
    auto digest = std::move(digest_result.value());
    if (!digest) {
        return core::Result<PackageSignatureEvidence>::Failure(
            {core::ErrorCode::kInternalError,
             "SHA-256 provider returned an empty digest session.",
             "package-signature-verifier", false, false});
    }

    std::uint64_t offset = 0;
    while (true) {
        auto chunk = reader_.ReadPackageChunk(
            package_reference, offset, kPackageChunkBytes);
        if (!chunk.ok()) {
            return core::Result<PackageSignatureEvidence>::Failure(chunk.error());
        }
        if (chunk.value().bytes.size() > kPackageChunkBytes ||
            (chunk.value().bytes.empty() && !chunk.value().end_of_file) ||
            offset > kMaximumPackageBytes ||
            chunk.value().bytes.size() > kMaximumPackageBytes - offset) {
            return core::Result<PackageSignatureEvidence>::Failure(
                Invalid("Package reader returned an invalid chunk or exceeded the size limit."));
        }
        if (!chunk.value().bytes.empty()) {
            auto updated = digest->Update(chunk.value().bytes);
            if (!updated.ok() || !updated.value()) {
                return core::Result<PackageSignatureEvidence>::Failure(updated.ok()
                    ? Denied("Package digest update failed.") : updated.error());
            }
            offset += chunk.value().bytes.size();
        }
        if (chunk.value().end_of_file) break;
    }

    if (offset == 0) {
        return core::Result<PackageSignatureEvidence>::Failure(
            Invalid("Empty packages cannot be installed."));
    }

    auto actual_digest = digest->Finish();
    if (!actual_digest.ok()) {
        return core::Result<PackageSignatureEvidence>::Failure(actual_digest.error());
    }
    if (actual_digest.value() != package_sha256) {
        return core::Result<PackageSignatureEvidence>::Failure(
            Denied("Computed package SHA-256 does not match the declared digest."));
    }

    const auto message = CanonicalMessage(envelope.value().key_id, actual_digest.value());
    if (!signatures_.Verify(trusted.value().ed25519_public_key,
                            message, envelope.value().signature)) {
        return core::Result<PackageSignatureEvidence>::Failure(
            Denied("Ed25519 package signature verification failed."));
    }

    const std::string evidence =
        "pkg-sig-v1:" + envelope.value().key_id + ":" + actual_digest.value();
    return core::Result<PackageSignatureEvidence>::Success(
        {true, actual_digest.value(), envelope.value().key_id, evidence});
}

}  // namespace adamz::install
