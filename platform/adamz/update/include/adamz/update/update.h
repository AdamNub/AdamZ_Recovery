#pragma once

#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::update {

struct UpdateCandidate {
    std::string package_reference;
    std::string version;
    std::string target_device_family;
    std::string signing_key_id;
    std::string digest;
};

struct VerificationReport {
    bool signature_valid{false};
    bool digest_valid{false};
    bool compatibility_valid{false};
    bool rollback_policy_valid{false};
    std::vector<std::string> failures;
};

class IUpdateService {
public:
    virtual ~IUpdateService() = default;
    virtual core::Result<std::vector<UpdateCandidate>> Check() = 0;
    virtual core::Result<VerificationReport> Verify(
        const UpdateCandidate& candidate) = 0;
    virtual core::Result<std::string> InstallApproved(
        const UpdateCandidate& candidate,
        const std::string& authorization_reference) = 0;
};

}  // namespace adamz::update
