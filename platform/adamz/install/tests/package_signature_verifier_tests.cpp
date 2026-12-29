#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "adamz/install/package_signature_verifier.h"

namespace {
using namespace adamz;

class FakeDigest final : public backup::IBackupDigestSession {
public:
    std::uint64_t hash{1469598103934665603ULL};
    core::Result<bool> Update(const std::vector<std::uint8_t>& bytes) override {
        for (auto byte : bytes) {
            hash ^= byte;
            hash *= 1099511628211ULL;
        }
        return core::Result<bool>::Success(true);
    }
    core::Result<std::string> Finish() override {
        std::ostringstream out;
        out << std::hex << std::setfill('0') << std::setw(16) << hash;
        const auto part = out.str();
        return core::Result<std::string>::Success(part + part + part + part);
    }
};

class FakeDigestProvider final : public backup::IBackupDigestProvider {
public:
    core::Result<std::unique_ptr<backup::IBackupDigestSession>> CreateSha256() override {
        std::unique_ptr<backup::IBackupDigestSession> value(new FakeDigest());
        return core::Result<std::unique_ptr<backup::IBackupDigestSession>>::Success(std::move(value));
    }
};

class FakeReader final : public install::IInstallPackageReader {
public:
    std::vector<std::uint8_t> package{1, 2, 3, 4, 5};
    install::PackageSignatureEnvelope envelope{
        "release-key", "", std::vector<std::uint8_t>(64, 7)};

    core::Result<install::PackageReadChunk> ReadPackageChunk(
        const std::string&, std::uint64_t offset, std::uint32_t maximum) override {
        if (offset > package.size() || maximum == 0) {
            return core::Result<install::PackageReadChunk>::Failure(
                {core::ErrorCode::kInvalidArgument, "bad test offset", "", false, false});
        }
        const auto amount = std::min<std::size_t>(maximum, package.size() - offset);
        install::PackageReadChunk chunk;
        chunk.bytes.assign(package.begin() + static_cast<std::ptrdiff_t>(offset),
                           package.begin() + static_cast<std::ptrdiff_t>(offset + amount));
        chunk.end_of_file = offset + amount == package.size();
        return core::Result<install::PackageReadChunk>::Success(std::move(chunk));
    }

    core::Result<install::PackageSignatureEnvelope> ReadSignature(
        const std::string&) override {
        return core::Result<install::PackageSignatureEnvelope>::Success(envelope);
    }
};

class FakeTrustStore final : public install::IInstallPackageTrustStore {
public:
    bool revoked{false};
    core::Result<install::TrustedPackageSigningKey> FindKey(
        const std::string& key_id) const override {
        return core::Result<install::TrustedPackageSigningKey>::Success(
            {key_id, std::vector<std::uint8_t>(32, 9), revoked});
    }
};

class FakeSignatureVerifier final : public device::IEd25519SignatureVerifier {
public:
    bool valid{true};
    mutable std::vector<std::uint8_t> last_message;
    bool Verify(const std::vector<std::uint8_t>&,
                const std::vector<std::uint8_t>& message,
                const std::vector<std::uint8_t>& signature) const override {
        last_message = message;
        return valid && signature.size() == 64;
    }
};

std::string Digest(const std::vector<std::uint8_t>& bytes) {
    FakeDigest digest;
    assert(digest.Update(bytes).ok());
    return digest.Finish().value();
}
}  // namespace

int main() {
    FakeReader reader;
    reader.envelope.signed_digest = Digest(reader.package);
    FakeTrustStore trust;
    FakeDigestProvider digests;
    FakeSignatureVerifier signatures;
    install::PinnedPackageSignatureVerifier verifier(reader, trust, digests, signatures);

    auto verified = verifier.Verify("package-ref", reader.envelope.signed_digest, "signature-ref");
    assert(verified.ok());
    assert(verified.value().valid);
    assert(verified.value().signer_key_id == "release-key");
    assert(verified.value().evidence_reference.find("pkg-sig-v1:") == 0);

    auto wrong_digest = verifier.Verify("package-ref", std::string(64, '0'), "signature-ref");
    assert(!wrong_digest.ok());

    trust.revoked = true;
    auto revoked = verifier.Verify("package-ref", reader.envelope.signed_digest, "signature-ref");
    assert(!revoked.ok());
    trust.revoked = false;

    signatures.valid = false;
    auto bad_signature = verifier.Verify("package-ref", reader.envelope.signed_digest, "signature-ref");
    assert(!bad_signature.ok());
    signatures.valid = true;

    reader.package.clear();
    reader.envelope.signed_digest = std::string(64, 'a');
    auto empty_package = verifier.Verify("package-ref", reader.envelope.signed_digest, "signature-ref");
    assert(!empty_package.ok());
    return 0;
}
