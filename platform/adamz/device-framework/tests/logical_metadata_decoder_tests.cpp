#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <vector>
#include "adamz/device/logical_metadata_decoder.h"
namespace {
class ZeroSha final : public adamz::device::ISha256Provider {
public:
 bool Digest(const std::uint8_t*,std::size_t,std::array<std::uint8_t,32>* out) const override {
  out->fill(0); return true;
 }
};
void P16(std::vector<std::uint8_t>& b,std::size_t o,std::uint16_t v){b[o]=v&255;b[o+1]=(v>>8)&255;}
void P32(std::vector<std::uint8_t>& b,std::size_t o,std::uint32_t v){for(int i=0;i<4;++i)b[o+i]=(v>>(8*i))&255;}
void P64(std::vector<std::uint8_t>& b,std::size_t o,std::uint64_t v){for(int i=0;i<8;++i)b[o+i]=(v>>(8*i))&255;}
void Name(std::vector<std::uint8_t>& b,std::size_t o,const char* s){for(std::size_t i=0;s[i];++i)b[o+i]=static_cast<std::uint8_t>(s[i]);}
std::vector<std::uint8_t> Image(){
 std::vector<std::uint8_t> b(16384,0);
 for(std::size_t o:{std::size_t(0),std::size_t(4096)}){
  P32(b,o,0x616c4467);P32(b,o+4,52);P32(b,o+40,4096);P32(b,o+44,1);P32(b,o+48,512);
 }
 const std::size_t h=8192;P32(b,h,0x414c5030);P16(b,h+4,10);P16(b,h+6,0);P32(b,h+8,128);P32(b,h+44,188);
 P32(b,h+80,0);P32(b,h+84,1);P32(b,h+88,52);
 P32(b,h+92,52);P32(b,h+96,1);P32(b,h+100,24);
 P32(b,h+104,76);P32(b,h+108,1);P32(b,h+112,48);
 P32(b,h+116,124);P32(b,h+120,1);P32(b,h+124,64);
 const std::size_t t=h+128;
 Name(b,t,"system");P32(b,t+36,0);P32(b,t+40,0);P32(b,t+44,1);P32(b,t+48,0);
 P64(b,t+52,8);P32(b,t+60,0);P64(b,t+64,32);P32(b,t+72,0);
 Name(b,t+76,"default");P32(b,t+112,0);P64(b,t+116,8192);
 P64(b,t+124,32);P32(b,t+132,512);P32(b,t+136,0);P64(b,t+140,1024*1024);
 Name(b,t+148,"super");P32(b,t+184,0);
 std::copy(b.begin()+8192,b.begin()+12288,b.begin()+12288);
 return b;
}
}
int main(){
 using namespace adamz;ZeroSha sha;device::LogicalMetadataDecoder decoder;
 auto bytes=Image();auto parsed=decoder.Decode(bytes,"hw",9,0,"fixture:super",sha);
 assert(parsed.ok());assert(parsed.value().partitions.size()==1);
 assert(parsed.value().partitions[0].name=="system");
 assert(parsed.value().partitions[0].extents[0].sector_count==8);
 device::PartitionCatalogSnapshot catalog;
 catalog.identity={"Maker","Product","device","hw",true};catalog.generation=9;
 catalog.partitions={{"system",4096,"ext4",true,true,"catalog:evidence"}};
 assert(device::LogicalMetadataValidator().Validate(catalog,parsed.value()).ok());
 auto suffixed=bytes;
 P32(suffixed,8192+128+36,2);
 P32(suffixed,8192+128+76+36,1);
 P32(suffixed,8192+128+124+60,1);
 // Keep the authenticated backup metadata copy semantically identical.
 P32(suffixed,12288+128+36,2);
 P32(suffixed,12288+128+76+36,1);
 P32(suffixed,12288+128+124+60,1);
 auto suffix_result=decoder.Decode(suffixed,"hw",9,0,"fixture:super",sha);
 assert(suffix_result.ok());
 assert(suffix_result.value().partitions[0].name=="system_a");
 assert(suffix_result.value().groups[0].name=="default_a");
 assert(suffix_result.value().block_devices[0].name=="super_a");
 auto bad_geometry=bytes;bad_geometry[0]=0;
 assert(decoder.Decode(bad_geometry,"hw",9,0,"fixture:super",sha).ok());
 auto bad_header=bytes;bad_header[8192]=0;
 assert(decoder.Decode(bad_header,"hw",9,0,"fixture:super",sha).ok());
 auto bad_checksum=bytes;bad_checksum[8192+12]=1;
 assert(decoder.Decode(bad_checksum,"hw",9,0,"fixture:super",sha).ok());
 auto bad_both=bad_checksum;bad_both[12288+12]=1;
 assert(!decoder.Decode(bad_both,"hw",9,0,"fixture:super",sha).ok());
 auto truncated=bytes;truncated.resize(9000);
 assert(!decoder.Decode(truncated,"hw",9,0,"fixture:super",sha).ok());
 assert(!decoder.Decode(bytes,"hw",9,1,"fixture:super",sha).ok());
 auto bad_table=bytes;bad_table[8192+128+52+8]=2;bad_table[12288+128+52+8]=2;
 assert(!decoder.Decode(bad_table,"hw",9,0,"fixture:super",sha).ok());
 auto divergent_backup=bytes;
 Name(divergent_backup,12288+128,"vendor");
 assert(!decoder.Decode(divergent_backup,"hw",9,0,"fixture:super",sha).ok());
 return 0;
}
