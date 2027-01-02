#include "adamz/device/logical_metadata_decoder.h"
#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <set>
#include <utility>
namespace adamz::device {
namespace {
constexpr std::uint32_t kGeometryMagic=0x616c4467, kHeaderMagic=0x414c5030;
constexpr std::uint64_t kMetadataStart=8192, kSector=512;
core::Error Bad(const std::string& m, core::ErrorCode c=core::ErrorCode::kInvalidArgument) {
 return core::Error{c,m,"",false,false};
}
bool In(std::size_t n,std::uint64_t o,std::uint64_t l) {
 return o<=n && l<=n-static_cast<std::size_t>(o);
}
bool U16(const std::vector<std::uint8_t>& b,std::size_t o,std::uint16_t* v) {
 if(!In(b.size(),o,2)) return false; *v=std::uint16_t(b[o])|(std::uint16_t(b[o+1])<<8); return true;
}
bool U32(const std::vector<std::uint8_t>& b,std::size_t o,std::uint32_t* v) {
 if(!In(b.size(),o,4)) return false;
 *v=std::uint32_t(b[o])|(std::uint32_t(b[o+1])<<8)|(std::uint32_t(b[o+2])<<16)|(std::uint32_t(b[o+3])<<24); return true;
}
bool U64(const std::vector<std::uint8_t>& b,std::size_t o,std::uint64_t* v) {
 std::uint32_t a,z; if(!U32(b,o,&a)||!U32(b,o+4,&z)) return false;
 *v=std::uint64_t(a)|(std::uint64_t(z)<<32); return true;
}
bool ReadName(const std::vector<std::uint8_t>& b,std::size_t o,std::size_t n,std::string* s,bool allow_dash_dot=false) {
 if(!In(b.size(),o,n)) return false; std::size_t end=0;
 while(end<n && b[o+end]) ++end; if(end==0) return false;
 for(std::size_t i=end;i<n;++i) if(b[o+i]) return false;
 s->clear(); for(std::size_t i=0;i<end;++i) {
  auto c=b[o+i]; if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||(allow_dash_dot&&(c=='-'||c=='.')))) return false;
  s->push_back(static_cast<char>(c));
 } return true;
}
bool Digest(const ISha256Provider& p,const std::vector<std::uint8_t>& b,
            std::size_t o,std::size_t n,std::size_t checksum_offset,bool zero_checksum) {
 if(!In(b.size(),o,n)||!In(n,checksum_offset,32)) return false;
 std::vector<std::uint8_t> data(b.begin()+o,b.begin()+o+n);
 std::array<std::uint8_t,32> expected{},actual{};
 std::copy(data.begin()+checksum_offset,data.begin()+checksum_offset+32,expected.begin());
 if(zero_checksum) std::fill(data.begin()+checksum_offset,data.begin()+checksum_offset+32,0);
 return p.Digest(data.data(),data.size(),&actual)&&actual==expected;
}
struct Geo { std::uint32_t size,slots,block,struct_size; };
bool Geometry(const std::vector<std::uint8_t>& b,std::size_t o,const ISha256Provider& sha,Geo* g) {
 std::uint32_t magic;
 if(!U32(b,o,&magic)||magic!=kGeometryMagic||!U32(b,o+4,&g->struct_size)||
    g->struct_size!=52||!In(b.size(),o,g->struct_size)||
    !U32(b,o+40,&g->size)||!U32(b,o+44,&g->slots)||!U32(b,o+48,&g->block)||
    !Digest(sha,b,o,g->struct_size,8,true)) return false;
 return g->size&&g->size<=16*1024*1024&&g->size%kSector==0&&g->slots>=1&&g->slots<=26&&
        g->block>=kSector&&g->block%kSector==0;
}
bool Equivalent(const LogicalMetadataModel& a,const LogicalMetadataModel& b) {
 if(a.hardware_id!=b.hardware_id || a.catalog_generation!=b.catalog_generation ||
    a.metadata_slot!=b.metadata_slot ||
    a.geometry.metadata_max_size!=b.geometry.metadata_max_size ||
    a.geometry.slot_count!=b.geometry.slot_count ||
    a.geometry.logical_block_size!=b.geometry.logical_block_size ||
    a.geometry.primary_copy_offset!=b.geometry.primary_copy_offset ||
    a.geometry.backup_copy_offset!=b.geometry.backup_copy_offset ||
    a.virtual_ab_device!=b.virtual_ab_device || a.overlays_active!=b.overlays_active ||
    a.block_devices.size()!=b.block_devices.size() ||
    a.groups.size()!=b.groups.size() || a.partitions.size()!=b.partitions.size()) return false;
 for(std::size_t i=0;i<a.block_devices.size();++i) {
  const auto& x=a.block_devices[i]; const auto& y=b.block_devices[i];
  if(x.name!=y.name || x.size_bytes!=y.size_bytes ||
     x.first_logical_sector!=y.first_logical_sector) return false;
 }
 for(std::size_t i=0;i<a.groups.size();++i) {
  const auto& x=a.groups[i]; const auto& y=b.groups[i];
  if(x.name!=y.name || x.maximum_size_bytes!=y.maximum_size_bytes) return false;
 }
 for(std::size_t i=0;i<a.partitions.size();++i) {
  const auto& x=a.partitions[i]; const auto& y=b.partitions[i];
  if(x.name!=y.name || x.group_name!=y.group_name ||
     x.attributes!=y.attributes || x.extents.size()!=y.extents.size()) return false;
  for(std::size_t j=0;j<x.extents.size();++j) {
   const auto& xe=x.extents[j]; const auto& ye=y.extents[j];
   if(xe.logical_sector!=ye.logical_sector || xe.sector_count!=ye.sector_count ||
      xe.target!=ye.target || xe.block_device_name!=ye.block_device_name ||
      xe.physical_sector!=ye.physical_sector) return false;
  }
 }
 return true;
}
struct Desc { std::uint32_t offset,count,entry; };
bool Descriptor(const std::vector<std::uint8_t>& b,std::size_t o,Desc* d) {
 return U32(b,o,&d->offset)&&U32(b,o+4,&d->count)&&U32(b,o+8,&d->entry);
}
}
core::Result<LogicalMetadataModel> LogicalMetadataDecoder::Decode(
 const std::vector<std::uint8_t>& image,const std::string& hardware,
 std::uint64_t generation,std::uint32_t slot,const std::string& evidence,
 const ISha256Provider& sha) const {
 if(hardware.empty()||!generation||evidence.empty()||evidence.size()>256||image.size()<8192)
  return core::Result<LogicalMetadataModel>::Failure(Bad("Image identity, generation, or evidence is missing."));
 Geo primary_geometry{},backup_geometry{};
 const bool primary_geometry_ok=Geometry(image,0,sha,&primary_geometry);
 const bool backup_geometry_ok=Geometry(image,4096,sha,&backup_geometry);
 if(!primary_geometry_ok&&!backup_geometry_ok)
  return core::Result<LogicalMetadataModel>::Failure(Bad("Both geometry copies are malformed or checksum-invalid.",core::ErrorCode::kIntegrityFailure));
 if(primary_geometry_ok&&backup_geometry_ok&&
    (primary_geometry.size!=backup_geometry.size||primary_geometry.slots!=backup_geometry.slots||
     primary_geometry.block!=backup_geometry.block||primary_geometry.struct_size!=backup_geometry.struct_size))
  return core::Result<LogicalMetadataModel>::Failure(Bad("Primary and backup geometry disagree.",core::ErrorCode::kIntegrityFailure));
 const Geo a=primary_geometry_ok?primary_geometry:backup_geometry;
 if(slot>=a.slots) return core::Result<LogicalMetadataModel>::Failure(Bad("Metadata slot is out of range."));
 const std::uint64_t mo=kMetadataStart+std::uint64_t(slot)*a.size;
 const std::uint64_t backup_mo=kMetadataStart+std::uint64_t(a.slots)*a.size+std::uint64_t(slot)*a.size;
 if(!In(image.size(),mo,a.size)||a.size<128)
  return core::Result<LogicalMetadataModel>::Failure(Bad("Selected primary metadata copy is outside image bounds."));
 auto parse_copy = [&](std::uint64_t copy_offset) -> core::Result<LogicalMetadataModel> {
 const auto h=static_cast<std::size_t>(copy_offset);
 std::uint32_t magic,hs,ts; std::uint16_t major,minor;
 if(!U32(image,h,&magic)||!U16(image,h+4,&major)||!U16(image,h+6,&minor)||
    !U32(image,h+8,&hs)||!U32(image,h+44,&ts)||magic!=kHeaderMagic||major!=10||
    minor>2||hs!=(minor<2?128U:256U)||hs>a.size||ts>a.size-hs||!In(image.size(),copy_offset,hs+ts))
  return core::Result<LogicalMetadataModel>::Failure(Bad("Unsupported or malformed liblp header."));
 if(!Digest(sha,image,h,hs,12,true)||
    !In(image.size(),h+hs,ts)) return core::Result<LogicalMetadataModel>::Failure(Bad("Header checksum or table bounds failed.",core::ErrorCode::kIntegrityFailure));
 // Table checksum occupies bytes 48..79 in the header; validate separately.
 std::array<std::uint8_t,32> table_expected{},table_actual{};
 std::copy(image.begin()+h+48,image.begin()+h+80,table_expected.begin());
 if(!sha.Digest(image.data()+h+hs,ts,&table_actual)||table_actual!=table_expected)
  return core::Result<LogicalMetadataModel>::Failure(Bad("Table SHA-256 checksum mismatch.",core::ErrorCode::kIntegrityFailure));
 Desc d[4]{}; const std::uint32_t sizes[]={52,24,48,64},limits[]={4096,65536,256,32};
 for(int i=0;i<4;++i) {
  if(!Descriptor(image,h+80+i*12,&d[i])||d[i].entry!=sizes[i]||
     d[i].count>limits[i]||((i==2||i==3)&&d[i].count==0)||
     std::uint64_t(d[i].count)*d[i].entry>std::numeric_limits<std::uint32_t>::max()||
     d[i].offset>ts||std::uint64_t(d[i].count)*d[i].entry>ts-d[i].offset)
   return core::Result<LogicalMetadataModel>::Failure(Bad("Invalid table descriptor."));
 }
 std::vector<std::pair<std::uint32_t,std::uint32_t>> ranges;
 for(const auto& x:d) if(x.count) ranges.emplace_back(x.offset,x.offset+x.count*x.entry);
 std::sort(ranges.begin(),ranges.end()); std::uint32_t cursor=0;
 for(const auto& x:ranges) { if(x.first!=cursor) return core::Result<LogicalMetadataModel>::Failure(Bad("Table ranges overlap or have gaps.")); cursor=x.second; }
 if(cursor!=ts) return core::Result<LogicalMetadataModel>::Failure(Bad("Table descriptors do not cover tables_size."));
 auto tab=[&](int i){return h+hs+d[i].offset;};
 LogicalMetadataModel out; out.hardware_id=hardware; out.catalog_generation=generation; out.metadata_slot=slot; out.source_evidence_reference=evidence;
 std::uint32_t header_flags=0;
 if(hs>=132 && !U32(image,h+128,&header_flags))
  return core::Result<LogicalMetadataModel>::Failure(Bad("Expanded metadata header flags are truncated."));
 if(hs==256) for(std::size_t i=h+132;i<h+256;++i) if(image[i]!=0)
  return core::Result<LogicalMetadataModel>::Failure(Bad("Expanded metadata header reserved bytes must be zero."));
 out.virtual_ab_device=(header_flags&1U)!=0;
 out.overlays_active=(header_flags&2U)!=0;
 out.geometry={a.size,a.slots,a.block,kMetadataStart+std::uint64_t(slot)*a.size,
               kMetadataStart+std::uint64_t(a.slots)*a.size+std::uint64_t(slot)*a.size};
 const char slot_suffix=static_cast<char>('a'+slot);
 std::set<std::string> names;
 for(std::uint32_t i=0;i<d[3].count;++i) {
  std::size_t o=tab(3)+i*64; LogicalMetadataBlockDevice x; std::uint32_t align,off,flags;
  if(!U64(image,o,&x.first_logical_sector)||!U32(image,o+8,&align)||!U32(image,o+12,&off)||
     !U64(image,o+16,&x.size_bytes)||!ReadName(image,o+24,36,&x.name,true)||!U32(image,o+60,&flags)||
     !x.size_bytes||x.first_logical_sector>x.size_bytes/kSector||(align&&(align%kSector||off>=align))||(!align&&off)||
     (flags&~1U))
   return core::Result<LogicalMetadataModel>::Failure(Bad("Malformed block-device entry."));
  if(flags&1U) x.name += std::string("_")+slot_suffix;
  if(x.name.size()>36) return core::Result<LogicalMetadataModel>::Failure(Bad("Slot-suffixed block-device name exceeds liblp limit."));
  if(!names.insert(x.name).second) return core::Result<LogicalMetadataModel>::Failure(Bad("Duplicate block-device name after slot suffixing."));
  out.block_devices.push_back(std::move(x));
 }
 names.clear();
 for(std::uint32_t i=0;i<d[2].count;++i) {
  std::size_t o=tab(2)+i*48; LogicalMetadataGroup x; std::uint32_t flags;
  if(!ReadName(image,o,36,&x.name,true)||!U32(image,o+36,&flags)||!U64(image,o+40,&x.maximum_size_bytes)||
     (flags&~1U))
   return core::Result<LogicalMetadataModel>::Failure(Bad("Malformed group entry."));
  if(flags&1U) x.name += std::string("_")+slot_suffix;
  if(x.name.size()>36) return core::Result<LogicalMetadataModel>::Failure(Bad("Slot-suffixed group name exceeds liblp limit."));
  if(!names.insert(x.name).second) return core::Result<LogicalMetadataModel>::Failure(Bad("Duplicate group name after slot suffixing."));
  out.groups.push_back(std::move(x));
 }
 struct RawExtent { std::uint64_t sectors,data; std::uint32_t type,source; };
 std::vector<RawExtent> extents;
 for(std::uint32_t i=0;i<d[1].count;++i) {
  std::size_t o=tab(1)+i*24; RawExtent x{};
  if(!U64(image,o,&x.sectors)||!U32(image,o+8,&x.type)||!U64(image,o+12,&x.data)||!U32(image,o+20,&x.source)||
     !x.sectors||(x.type!=0&&x.type!=1)||(x.type==1&&(x.data||x.source))||
     (x.type==0&&x.source>=out.block_devices.size()))
   return core::Result<LogicalMetadataModel>::Failure(Bad("Malformed or unsupported extent entry."));
  extents.push_back(x);
 }
 names.clear();
 std::vector<bool> extent_claimed(extents.size(),false);
 std::map<std::string,std::vector<std::pair<std::uint64_t,std::uint64_t>>> physical_ranges;
 for(std::uint32_t i=0;i<d[0].count;++i) {
  std::size_t o=tab(0)+i*52; LogicalMetadataPartition p; std::uint32_t first,count,group;
  if(!ReadName(image,o,36,&p.name)||!U32(image,o+36,&p.attributes)||!U32(image,o+40,&first)||
     !U32(image,o+44,&count)||!U32(image,o+48,&group)||(p.attributes&~15U)||!count||
     first>extents.size()||count>extents.size()-first||group>=out.groups.size())
   return core::Result<LogicalMetadataModel>::Failure(Bad("Malformed logical partition entry."));
  const std::uint32_t valid_attributes=minor>=1?15U:3U;
  if(p.attributes&~valid_attributes) return core::Result<LogicalMetadataModel>::Failure(Bad("Partition attributes are invalid for this metadata version."));
  if(p.attributes&2U) { p.name += std::string("_")+slot_suffix; p.attributes &= ~2U; }
  if(p.name.size()>36) return core::Result<LogicalMetadataModel>::Failure(Bad("Slot-suffixed partition name exceeds liblp limit."));
  if(!names.insert(p.name).second) return core::Result<LogicalMetadataModel>::Failure(Bad("Duplicate partition name after slot suffixing."));
  p.group_name=out.groups[group].name; std::uint64_t logical=0;
  for(std::uint32_t n=0;n<count;++n) {
   if(extent_claimed[first+n]) return core::Result<LogicalMetadataModel>::Failure(Bad("An extent is assigned to multiple partitions."));
   extent_claimed[first+n]=true;
   const auto& raw=extents[first+n]; LogicalMetadataExtent e; e.logical_sector=logical; e.sector_count=raw.sectors;
   if(raw.type==0) {
    const auto& dev=out.block_devices[raw.source]; e.target=LogicalExtentTarget::kLinear;
    e.block_device_name=dev.name; e.physical_sector=raw.data;
    if(raw.data<dev.first_logical_sector||raw.data>dev.size_bytes/kSector||
       raw.sectors>dev.size_bytes/kSector-raw.data)
     return core::Result<LogicalMetadataModel>::Failure(Bad("Linear extent exceeds physical device bounds."));
    auto& intervals=physical_ranges[dev.name];
    const auto finish=raw.data+raw.sectors;
    for(const auto& interval:intervals) if(raw.data<interval.second&&interval.first<finish)
     return core::Result<LogicalMetadataModel>::Failure(Bad("Physical extents overlap."));
    intervals.emplace_back(raw.data,finish);
   } else e.target=LogicalExtentTarget::kZero;
   if(raw.sectors%(a.block/kSector)!=0 || (raw.type==0 && raw.data%(a.block/kSector)!=0))
    return core::Result<LogicalMetadataModel>::Failure(Bad("Extent violates logical block alignment."));
   if(raw.sectors>std::numeric_limits<std::uint64_t>::max()-logical)
    return core::Result<LogicalMetadataModel>::Failure(Bad("Logical extent length overflows."));
   logical+=raw.sectors; p.extents.push_back(std::move(e));
  }
  out.partitions.push_back(std::move(p));
 }
 if(std::find(extent_claimed.begin(),extent_claimed.end(),false)!=extent_claimed.end())
  return core::Result<LogicalMetadataModel>::Failure(Bad("Metadata contains unreferenced extents."));
 if(a.size==0 || a.slots==0 ||
    std::uint64_t(a.size)>(std::numeric_limits<std::uint64_t>::max()-kMetadataStart)/2 ||
    std::uint64_t(a.slots)>(std::numeric_limits<std::uint64_t>::max()-kMetadataStart)/(2*std::uint64_t(a.size)))
  return core::Result<LogicalMetadataModel>::Failure(Bad("Super metadata region calculation overflows."));
 const std::uint64_t metadata_region_bytes=kMetadataStart+2*std::uint64_t(a.size)*a.slots;
 const auto& super_device=out.block_devices.front();
 if(super_device.first_logical_sector>super_device.size_bytes/kSector ||
    super_device.first_logical_sector*kSector<metadata_region_bytes)
  return core::Result<LogicalMetadataModel>::Failure(Bad("Super metadata region overlaps logical partition allocation."));
 return core::Result<LogicalMetadataModel>::Success(std::move(out));
 };
 auto primary_result=parse_copy(mo);
 core::Result<LogicalMetadataModel> backup_result =
     core::Result<LogicalMetadataModel>::Failure(Bad("Backup metadata copy is outside image bounds."));
 if(In(image.size(),backup_mo,a.size)) backup_result=parse_copy(backup_mo);
 if(primary_result.ok() && backup_result.ok()) {
  if(!Equivalent(primary_result.value(),backup_result.value()))
   return core::Result<LogicalMetadataModel>::Failure(
       Bad("Valid primary and backup metadata copies disagree.",core::ErrorCode::kIntegrityFailure));
  return primary_result;
 }
 if(primary_result.ok()) return primary_result;
 if(backup_result.ok()) return backup_result;
 return primary_result;
}
} // namespace adamz::device
