#pragma once

#include <cstdint>
#include <string>

#include "adamz/core/types.h"

namespace adamz::update {

struct SigningCertificateInfo {
    std::string key_id;
    std::string fingerprint_sha256;
    std::uint64_t not_before_unix_seconds{0};
    std::uint64_t not_after_unix_seconds{0};
    bool revoked{false};
};

struct UpdatePackageManifest {
    std::string hardware_id;
    std::string package_version;
    std::string expected_sha256;
    std::uint64_t package_size_bytes{0};
    std::string signer_key_id;
};

struct UpdatePackageVerificationInput {
    UpdatePackageManifest manifest;
    std::string computed_sha256;
    std::uint64_t actual_size_bytes{0};
    bool signature_valid{false};
    std::string expected_hardware_id;
    std::uint64_t now_unix_seconds{0};
};

class ICertificateTrustLookup {
public:
    virtual ~ICertificateTrustLookup() = default;
    virtual core::Result<SigningCertificateInfo> Lookup(const std::string& key_id) const = 0;
};

struct UpdateVerificationOutcome {
    bool verified{false};
    std::string signer_key_id;
    std::string cert_fingerprint_sha256;
    std::string package_sha256;
    bool installation_permitted{false};  // Remains false until approval & writer gates pass.
};

// Fail-closed verifier checking package size, SHA-256 digest match,
// hardware-ID binding, signing-certificate validity/expiry/revocation,
// and signature verification evidence.
class UpdatePackageVerifier final {
public:
    explicit UpdatePackageVerifier(const ICertificateTrustLookup& trust_lookup);

    core::Result<UpdateVerificationOutcome> Verify(
        const UpdatePackageVerificationInput& input) const;

private:
    const ICertificateTrustLookup& trust_lookup_;
};

}  // namespace adamz::update
