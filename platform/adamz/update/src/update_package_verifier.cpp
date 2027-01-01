#include "adamz/update/update_package_verifier.h"

#include <algorithm>
#include <cctype>

namespace adamz::update {
namespace {

core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "update-package-verifier", false, false};
}

bool IsHexDigest(const std::string& s) {
    return s.size() == 64 &&
           std::all_of(s.begin(), s.end(), [](unsigned char c) {
               return std::isxdigit(c) != 0;
           });
}

std::string ToLowerHex(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

}  // namespace

UpdatePackageVerifier::UpdatePackageVerifier(const ICertificateTrustLookup& trust_lookup)
    : trust_lookup_(trust_lookup) {}

core::Result<UpdateVerificationOutcome> UpdatePackageVerifier::Verify(
    const UpdatePackageVerificationInput& input) const {
    const auto& m = input.manifest;
    if (m.hardware_id.empty() || m.package_version.empty() ||
        m.signer_key_id.empty() || m.package_size_bytes == 0 ||
        input.expected_hardware_id.empty() || input.now_unix_seconds == 0) {
        return core::Result<UpdateVerificationOutcome>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument,
                      "Update verification input is incomplete"));
    }
    if (m.hardware_id != input.expected_hardware_id) {
        return core::Result<UpdateVerificationOutcome>::Failure(
            MakeError(core::ErrorCode::kDeviceIdentityMismatch,
                      "Package hardware ID does not match verified device"));
    }
    if (input.actual_size_bytes == 0 || input.actual_size_bytes != m.package_size_bytes) {
        return core::Result<UpdateVerificationOutcome>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure,
                      "Package size does not match manifest"));
    }
    if (!IsHexDigest(m.expected_sha256) || !IsHexDigest(input.computed_sha256) ||
        ToLowerHex(m.expected_sha256) != ToLowerHex(input.computed_sha256)) {
        return core::Result<UpdateVerificationOutcome>::Failure(
            MakeError(core::ErrorCode::kIntegrityFailure,
                      "Package SHA-256 digest mismatch"));
    }

    auto cert_res = trust_lookup_.Lookup(m.signer_key_id);
    if (!cert_res.ok()) {
        return core::Result<UpdateVerificationOutcome>::Failure(
            MakeError(core::ErrorCode::kSignatureInvalid,
                      "Signing certificate is untrusted or missing"));
    }
    const auto& cert = cert_res.value();
    if (cert.key_id != m.signer_key_id || !IsHexDigest(cert.fingerprint_sha256)) {
        return core::Result<UpdateVerificationOutcome>::Failure(
            MakeError(core::ErrorCode::kSignatureInvalid,
                      "Signing certificate metadata is invalid"));
    }
    if (cert.revoked) {
        return core::Result<UpdateVerificationOutcome>::Failure(
            MakeError(core::ErrorCode::kSignatureInvalid,
                      "Signing certificate has been revoked"));
    }
    if (cert.not_before_unix_seconds == 0 ||
        cert.not_after_unix_seconds <= cert.not_before_unix_seconds ||
        input.now_unix_seconds < cert.not_before_unix_seconds ||
        input.now_unix_seconds > cert.not_after_unix_seconds) {
        return core::Result<UpdateVerificationOutcome>::Failure(
            MakeError(core::ErrorCode::kSignatureInvalid,
                      "Signing certificate is expired or not yet valid"));
    }
    if (!input.signature_valid) {
        return core::Result<UpdateVerificationOutcome>::Failure(
            MakeError(core::ErrorCode::kSignatureInvalid,
                      "Package cryptographic signature verification failed"));
    }

    UpdateVerificationOutcome outcome;
    outcome.verified = true;
    outcome.signer_key_id = cert.key_id;
    outcome.cert_fingerprint_sha256 = ToLowerHex(cert.fingerprint_sha256);
    outcome.package_sha256 = ToLowerHex(input.computed_sha256);
    outcome.installation_permitted = false;
    return core::Result<UpdateVerificationOutcome>::Success(std::move(outcome));
}

}  // namespace adamz::update
