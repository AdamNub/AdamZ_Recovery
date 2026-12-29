#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/backup/streaming_backup_service.h"
#include "adamz/device/signed_profile_bundle.h"
#include "adamz/install/install_preflight.h"

namespace adamz::install {

struct PackageReadChunk {
    std::vector<std::uint8_t> bytes;
    bool end_of_file{false};
};

struct PackageSignatureEnvelope {
    std::string key_id;
    std::string signed_digest;
    std::vector<std::uint8_t> signature;
};

struct TrustedPackageSigningKey {
    std::string key_id;
    std::vector<std::uint8_t> ed25519_public_key;
    bool revoked{false};
};

class IInstallPackageReader {
public:
    virtual ~IInstallPackageReader() = default;
    virtual core::Result<PackageReadChunk> ReadPackageChunk(
        const std::string& package_reference,
        std::uint64_t offset,
        std::uint32_t maximum_bytes) = 0;
    virtual core::Result<PackageSignatureEnvelope> ReadSignature(
        const std::string& signature_reference) = 0;
};

class IInstallPackageTrustStore {
public:
    virtual ~IInstallPackageTrustStore() = default;
    virtual core::Result<TrustedPackageSigningKey> FindKey(
        const std::string& key_id) const = 0;
};

// Verifies the actual package byte stream, its SHA-256 digest, and an Ed25519
// signature from a pinned, non-revoked trust-store key.
class PinnedPackageSignatureVerifier final : public IPackageSignatureVerifier {
public:
    PinnedPackageSignatureVerifier(
        IInstallPackageReader& reader,
        const IInstallPackageTrustStore& trust_store,
        backup::IBackupDigestProvider& digests,
        const device::IEd25519SignatureVerifier& signatures)
        : reader_(reader), trust_store_(trust_store), digests_(digests),
          signatures_(signatures) {}

    core::Result<PackageSignatureEvidence> Verify(
        const std::string& package_reference,
        const std::string& package_sha256,
        const std::string& signature_reference) override;

private:
    IInstallPackageReader& reader_;
    const IInstallPackageTrustStore& trust_store_;
    backup::IBackupDigestProvider& digests_;
    const device::IEd25519SignatureVerifier& signatures_;
};

}  // namespace adamz::install
