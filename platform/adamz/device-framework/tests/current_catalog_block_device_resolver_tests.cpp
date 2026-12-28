#include <cassert>
#include <string>
#include <vector>
#include "adamz/device/current_catalog_block_device_resolver.h"
namespace {
using namespace adamz;
class FakeEvidence:public device::IPartitionMappingEvidenceSource{
public:
 adamz::core::Result<std::vector<device::PartitionMappingEvidence>> ReadMappings(const device::PartitionCatalogSnapshot& s) override{
  ++calls;if(fail)return adamz::core::Result<std::vector<device::PartitionMappingEvidence>>::Failure({adamz::core::ErrorCode::kIoFailure,"probe unavailable","fake",false,false});
  auto copy=items;for(auto& x:copy)x.catalog_generation=s.generation;
  return adamz::core::Result<std::vector<device::PartitionMappingEvidence>>::Success(copy);
 }
 std::vector<device::PartitionMappingEvidence> items{{"misc","hw-1","opaque:misc",4096,1,"probe:misc"}};
 bool fail{false};int calls{0};
};
class FakeNodes:public device::IVerifiedBlockDeviceNodeSource{
public:
 adamz::core::Result<device::VerifiedBlockDeviceTarget> ResolveVerifiedMapping(const device::VerifiedPartitionMapping& m) override{
  ++calls;last=m.opaque_target_reference;
  if(fail)return adamz::core::Result<device::VerifiedBlockDeviceTarget>::Failure({adamz::core::ErrorCode::kIoFailure,"node unavailable","fake",false,false});
  return adamz::core::Result<device::VerifiedBlockDeviceTarget>::Success(target);
 }
 device::VerifiedBlockDeviceTarget target{"/dev/block/dm-0",253,1,4096};
 bool fail{false};int calls{0};std::string last;
};
}
int main(){
 device::PartitionCatalog catalog;
 recovery::DeviceIdentity id{"Maker","Product","codename","hw-1",true};
 recovery::PartitionInfo misc{"misc",4096,"unknown",false,false,"catalog:misc"};
 assert(catalog.Replace(id,{misc},"snapshot").ok());
 FakeEvidence evidence;FakeNodes nodes;
 device::CurrentCatalogBlockDeviceResolver resolver(catalog,evidence,nodes);
 auto good=resolver.Resolve("opaque:misc");assert(good.ok());assert(good.value().expected_size_bytes==4096);
 assert(nodes.last=="opaque:misc"&&evidence.calls==1&&nodes.calls==1);
 assert(!resolver.Resolve("not-mapped").ok());assert(nodes.calls==1);
 evidence.fail=true;assert(!resolver.Resolve("opaque:misc").ok());evidence.fail=false;
 nodes.target.expected_size_bytes=2048;assert(!resolver.Resolve("opaque:misc").ok());nodes.target.expected_size_bytes=4096;
 nodes.fail=true;assert(!resolver.Resolve("opaque:misc").ok());nodes.fail=false;
 assert(catalog.Replace(id,{misc},"refresh").ok());
 assert(resolver.Resolve("opaque:misc").ok());
 return 0;
}
