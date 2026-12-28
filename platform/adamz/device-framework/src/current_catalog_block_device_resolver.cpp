#include "adamz/device/current_catalog_block_device_resolver.h"
#include <utility>
namespace adamz::device {
namespace {
core::Error Invalid(const std::string& m){return {core::ErrorCode::kInvalidArgument,m,"current-catalog-block-device-resolver",false,false};}
core::Error Denied(const std::string& m){return {core::ErrorCode::kPreconditionFailed,m,"current-catalog-block-device-resolver",false,false};}
}
core::Result<VerifiedBlockDeviceTarget> CurrentCatalogBlockDeviceResolver::Resolve(const std::string& ref){
 if(ref.empty()||ref.size()>256)
  return core::Result<VerifiedBlockDeviceTarget>::Failure(Invalid("Opaque target reference is empty or oversized."));
 auto snapshot=catalog_.Snapshot();
 if(!snapshot.ok()) return core::Result<VerifiedBlockDeviceTarget>::Failure(snapshot.error());
 auto raw=evidence_.ReadMappings(snapshot.value());
 if(!raw.ok()) return core::Result<VerifiedBlockDeviceTarget>::Failure(raw.error());
 auto verified=verifier_.Verify(snapshot.value(),raw.value());
 if(!verified.ok()) return core::Result<VerifiedBlockDeviceTarget>::Failure(verified.error());
 const VerifiedPartitionMapping* match=nullptr;
 for(const auto& item:verified.value()){
  if(item.opaque_target_reference!=ref) continue;
  if(match) return core::Result<VerifiedBlockDeviceTarget>::Failure(Denied("Opaque reference resolves ambiguously."));
  match=&item;
 }
 if(!match) return core::Result<VerifiedBlockDeviceTarget>::Failure(Denied("Reference is absent from current verified mappings."));
 auto target=nodes_.ResolveVerifiedMapping(*match);
 if(!target.ok()) return core::Result<VerifiedBlockDeviceTarget>::Failure(target.error());
 if(target.value().expected_size_bytes!=match->size_bytes ||
    target.value().canonical_device_node.empty() ||
    (target.value().expected_major==0 && target.value().expected_minor==0))
  return core::Result<VerifiedBlockDeviceTarget>::Failure(Denied("Resolved node identity or capacity mismatches verified mapping."));
 return core::Result<VerifiedBlockDeviceTarget>::Success(std::move(target.value()));
}
} // namespace adamz::device
