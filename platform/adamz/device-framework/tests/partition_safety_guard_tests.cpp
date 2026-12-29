#include <cassert>

#include "adamz/core/types.h"
#include "adamz/security/authorization.h"

namespace {
class FixedMonotonicClock final : public adamz::security::ITrustedMonotonicClock {
public:
    std::uint64_t NowSeconds() const override { return 100; }
};

class AcceptingPresenceVerifier final
    : public adamz::security::ITrustedUserPresenceVerifier {
public:
    adamz::core::Result<bool> VerifyAndConsume(
        const adamz::security::ApprovalScope&,
        const std::string& evidence_reference,
        std::uint64_t) override {
        return adamz::core::Result<bool>::Success(!evidence_reference.empty());
    }
};
}  // namespace

#include "adamz/device/partition_safety_guard.h"

int main() {
    using namespace adamz;
    device::PartitionCatalogSnapshot catalog;
    catalog.identity = {"Maker", "Product", "codename", "hw-1", true};
    catalog.generation = 7;
    catalog.partitions.push_back(
        {"system", 4096, "ext4", true, true, "catalog:system"});
    recovery::DeviceIdentity current{"Maker", "Product", "codename", "hw-1", true};
    device::VerifiedPartitionMapping mapping{
        "system", "target:system", 4096, 7, "mapping:evidence"};

    AcceptingPresenceVerifier verifier;
    FixedMonotonicClock clock;
    security::AuthorizationRegistry approvals(verifier, clock);
    security::ApprovalScope scope{"ui", "flash", "system", "fp-123", 1000};
    assert(approvals.RegisterApproval("grant-1", scope, "presence-1").ok());

    device::PartitionSafetyGuard guard;
    device::PartitionSafetyRequest request{
        "ui", device::PartitionOperation::kFlash, "system",
        "fp-123", "grant-1", 2048};
    auto permit = guard.Authorize(catalog, current, mapping, request, approvals);
    assert(permit.ok());
    assert(permit.value().opaque_target_reference == "target:system");

    // The one-time approval cannot be replayed.
    assert(!guard.Authorize(catalog, current, mapping, request, approvals).ok());

    security::AuthorizationRegistry wrong_scope_approvals(verifier, clock);
    security::ApprovalScope wrong_scope{"ui", "wipe", "system", "fp-123", 1000};
    assert(wrong_scope_approvals.RegisterApproval("grant-2", wrong_scope, "presence-2").ok());
    auto wrong_operation = request;
    wrong_operation.approval_reference = "grant-2";
    assert(!guard.Authorize(catalog, current, mapping, wrong_operation,
                            wrong_scope_approvals).ok());

    security::AuthorizationRegistry size_approvals(verifier, clock);
    assert(size_approvals.RegisterApproval("grant-3", scope, "presence-3").ok());
    auto oversized = request;
    oversized.approval_reference = "grant-3";
    oversized.requested_bytes = 4097;
    assert(!guard.Authorize(catalog, current, mapping, oversized,
                            size_approvals).ok());

    security::AuthorizationRegistry stale_approvals(verifier, clock);
    assert(stale_approvals.RegisterApproval("grant-4", scope, "presence-4").ok());
    auto stale_mapping = mapping;
    auto stale_request = request;
    stale_request.approval_reference = "grant-4";
    stale_mapping.catalog_generation--;
    assert(!guard.Authorize(catalog, current, stale_mapping, stale_request,
                            stale_approvals).ok());

    security::AuthorizationRegistry identity_approvals(verifier, clock);
    assert(identity_approvals.RegisterApproval("grant-5", scope, "presence-5").ok());
    auto other_device = current;
    auto identity_request = request;
    identity_request.approval_reference = "grant-5";
    other_device.hardware_id = "hw-other";
    assert(!guard.Authorize(catalog, other_device, mapping, identity_request,
                            identity_approvals).ok());

    security::AuthorizationRegistry readonly_approvals(verifier, clock);
    assert(readonly_approvals.RegisterApproval("grant-6", scope, "presence-6").ok());
    auto readonly_catalog = catalog;
    readonly_catalog.partitions[0].writable = false;
    auto readonly_request = request;
    readonly_request.approval_reference = "grant-6";
    assert(!guard.Authorize(readonly_catalog, current, mapping, readonly_request,
                            readonly_approvals).ok());

    security::AuthorizationRegistry format_approvals(verifier, clock);
    security::ApprovalScope format_scope{"ui", "format", "system", "fp-format", 1000};
    assert(format_approvals.RegisterApproval("grant-7", format_scope, "presence-7").ok());
    auto format_request = request;
    format_request.operation = device::PartitionOperation::kFormat;
    format_request.parameters_fingerprint = "fp-format";
    format_request.approval_reference = "grant-7";
    auto raw_catalog = catalog;
    raw_catalog.partitions[0].mountable = false;
    assert(!guard.Authorize(raw_catalog, current, mapping, format_request,
                            format_approvals).ok());
    return 0;
}
