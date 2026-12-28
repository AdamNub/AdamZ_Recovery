#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <variant>

namespace adamz::core {

using OperationId = std::string;
using CapabilityId = std::string;
using ModuleId = std::string;

enum class CapabilityStatus {
    kSupportedTested,
    kSupportedUntested,
    kUnsupported,
    kUnknown,
};

struct Capability {
    CapabilityId id;
    CapabilityStatus status{CapabilityStatus::kUnknown};
    std::string provider;
    std::string evidence_reference;
    std::string limitation;
    std::uint64_t validated_at_unix_seconds{0};
};

enum class OperationState {
    kCreated,
    kPreflight,
    kAwaitingApproval,
    kRunning,
    kVerifying,
    kSucceeded,
    kFailed,
    kCancelled,
    kPartial,
    kRecoveryRequired,
};

enum class ErrorCode {
    kInvalidArgument,
    kUnsupportedCapability,
    kUnknownCapability,
    kDeviceIdentityMismatch,
    kAuthorizationRequired,
    kAuthorizationExpired,
    kPolicyDenied,
    kTargetNotFound,
    kPreconditionFailed,
    kResourceBusy,
    kIntegrityFailure,
    kSignatureInvalid,
    kStorageFull,
    kIoFailure,
    kTimeout,
    kCancelled,
    kPartialCompletion,
    kRecoveryRequired,
    kInvalidStateTransition,
    kInternalError,
};

struct Error {
    ErrorCode code{ErrorCode::kInternalError};
    std::string message;
    std::string diagnostic_reference;
    bool retryable{false};
    bool partial_state_possible{false};
};

template <typename T>
class Result {
public:
    static Result Success(T value) {
        return Result(std::variant<T, Error>(std::in_place_index<0>,
                                             std::move(value)));
    }

    static Result Failure(Error error) {
        return Result(std::variant<T, Error>(std::in_place_index<1>,
                                             std::move(error)));
    }

    bool ok() const noexcept { return value_.index() == 0; }
    const T& value() const { return std::get<0>(value_); }
    T& value() { return std::get<0>(value_); }
    const Error& error() const { return std::get<1>(value_); }

private:
    explicit Result(std::variant<T, Error> value) : value_(std::move(value)) {}
    std::variant<T, Error> value_;
};

}  // namespace adamz::core
