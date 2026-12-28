#include <cassert>
#include <string>
#include "adamz/device/linux_read_only_partition_reader.h"
namespace {
using namespace adamz::device;
class FakeResolver final:public IVerifiedBlockDeviceResolver{
public:
 adamz::core::Result<VerifiedBlockDeviceTarget> Resolve(const std::string& ref) override{
  ++calls;last=ref;if(fail)return adamz::core::Result<VerifiedBlockDeviceTarget>::Failure(
   {adamz::core::ErrorCode::kTargetNotFound,"unknown target","fixture",false,false});
  return adamz::core::Result<VerifiedBlockDeviceTarget>::Success(target);
 }
 VerifiedBlockDeviceTarget target{"/dev/block/dm-0",253,0,4096};
 bool fail{false};int calls{0};std::string last;
};
}
int main(){
 FakeResolver resolver;PosixReadOnlyPartitionRegionReader reader(resolver);
 resolver.fail=true;assert(!reader.Read("opaque",0,32).ok());resolver.fail=false;
 assert(!reader.Read("",0,32).ok());assert(!reader.Read("opaque",0,0).ok());
 assert(!reader.Read("opaque",0,4097).ok());assert(resolver.calls==1);
 resolver.target.canonical_device_node="/dev/block/../sda";assert(!reader.Read("opaque",0,32).ok());
 resolver.target.canonical_device_node="/tmp/not-block";assert(!reader.Read("opaque",0,32).ok());
 resolver.target.canonical_device_node="/dev/block/by-name/misc";assert(!reader.Read("opaque",0,32).ok());
 resolver.target.canonical_device_node="/dev/block/dm-0";resolver.target.expected_size_bytes=16;
 assert(!reader.Read("opaque",0,32).ok());resolver.target.expected_size_bytes=4096;
 assert(!reader.Read("opaque",4090,32).ok());
 resolver.target.canonical_device_node="/dev/block/null";
 // A missing or non-block direct child fails closed; never fall back to a path.
 assert(!reader.Read("opaque",0,32).ok());
 return 0;
}
