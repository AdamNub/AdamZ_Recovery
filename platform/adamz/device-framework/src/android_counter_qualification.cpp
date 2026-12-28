#include "adamz/device/android_counter_qualification.h"

namespace adamz::device {
namespace {

bool ValidToken(const std::string& value, std::size_t maximum) {
    if (value.empty() || value.size() > maximum) return false;
    for (unsigned char c : value) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' ||
              c == '-' || c == ':')) return false;
    }
    return true;
}

void AppendU16(std::vector<std::uint8_t>* out, std::size_t value) {
    out->push_back(static_cast<std::uint8_t>((value >> 8) & 0xff));
    out->push_back(static_cast<std::uint8_t>(value & 0xff));
}

bool AppendField(std::vector<std::uint8_t>* out, const std::string& value,
                 std::size_t maximum) {
    if (!ValidToken(value, maximum)) return false;
    AppendU16(out, value.size());
    out->insert(out->end(), value.begin(), value.end());
    return true;
}

core::Error Invalid(const char* message) {
    return {core::ErrorCode::kInvalidArgument, message,
            "android-counter-qualification", false, false};
}

}  // namespace

AndroidSecureCounterQualification::AndroidSecureCounterQualification(
    const IEd25519SignatureVerifier& signature_verifier)
    : signature_verifier_(signature_verifier) {}

std::vector<std::uint8_t>
AndroidSecureCounterQualification::CanonicalMessage(
    const SignedAndroidCounterProviderEvidence& evidence) {
    std::vector<std::uint8_t> out;
    const std::string domain = "ADAMZ_ANDROID_SECURE_COUNTER_V1";
    out.insert(out.end(), domain.begin(), domain.end());
    out.push_back(0);
    if (!AppendField(&out, evidence.signing_key_id, 64) ||
        !AppendField(&out, evidence.provider_id, 128) ||
        !AppendField(&out, evidence.provider_version, 64) ||
        !AppendField(&out, evidence.security_domain, 128)) return {};
    out.push_back(static_cast<std::uint8_t>(evidence.guarantees >> 24));
    out.push_back(static_cast<std::uint8_t>(evidence.guarantees >> 16));
    out.push_back(static_cast<std::uint8_t>(evidence.guarantees >> 8));
    out.push_back(static_cast<std::uint8_t>(evidence.guarantees));
    return out;
}

core::Result<bool> AndroidSecureCounterQualification::Verify(
    const SignedAndroidCounterProviderEvidence& evidence,
    const AndroidCounterQualificationPolicy& policy) const {
    if (policy.trusted_public_key.size() != 32 ||
        !ValidToken(policy.trusted_key_id, 64) ||
        !ValidToken(policy.expected_provider_id, 128) ||
        !ValidToken(policy.expected_provider_version, 64) ||
        !ValidToken(policy.expected_security_domain, 128) ||
        policy.required_guarantees == 0 ||
        (policy.required_guarantees & ~kRequiredAndroidCounterGuarantees) != 0) {
        return core::Result<bool>::Failure(Invalid("Invalid qualification policy"));
    }

    if (evidence.signature.size() != 64 ||
        evidence.signing_key_id != policy.trusted_key_id ||
        evidence.provider_id != policy.expected_provider_id ||
        evidence.provider_version != policy.expected_provider_version ||
        evidence.security_domain != policy.expected_security_domain ||
        (evidence.guarantees & policy.required_guarantees) !=
            policy.required_guarantees ||
        (evidence.guarantees & ~kRequiredAndroidCounterGuarantees) != 0) {
        return core::Result<bool>::Success(false);
    }

    const auto message = CanonicalMessage(evidence);
    if (message.empty()) {
        return core::Result<bool>::Failure(Invalid("Malformed provider evidence"));
    }
    return core::Result<bool>::Success(signature_verifier_.Verify(
        policy.trusted_public_key, message, evidence.signature));
}

}  // namespace adamz::device
