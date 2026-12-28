#pragma once
#include <string>
#include <vector>
#include "adamz/device/linux_read_only_partition_reader.h"
#include "adamz/device/partition_mapping.h"
namespace adamz::device {
class IPartitionMappingEvidenceSource {
public:
 virtual ~IPartitionMappingEvidenceSource()=default;
 virtual core::Result<std::vector<PartitionMappingEvidence>> ReadMappings(const PartitionCatalogSnapshot& catalog)=0;
};
class IVerifiedBlockDeviceNodeSource {
public:
 virtual ~IVerifiedBlockDeviceNodeSource()=default;
 virtual core::Result<VerifiedBlockDeviceTarget> ResolveVerifiedMapping(const VerifiedPartitionMapping& mapping)=0;
};
class CurrentCatalogBlockDeviceResolver final:public IVerifiedBlockDeviceResolver {
public:
 CurrentCatalogBlockDeviceResolver(PartitionCatalog& catalog,IPartitionMappingEvidenceSource& evidence,
                                   IVerifiedBlockDeviceNodeSource& nodes)
  :catalog_(catalog),evidence_(evidence),nodes_(nodes){}
 core::Result<VerifiedBlockDeviceTarget> Resolve(const std::string& opaque_target_reference) override;
private:
 PartitionCatalog& catalog_;
 IPartitionMappingEvidenceSource& evidence_;
 IVerifiedBlockDeviceNodeSource& nodes_;
 PartitionMappingVerifier verifier_;
};
} // namespace adamz::device
