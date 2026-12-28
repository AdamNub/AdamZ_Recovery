#include <cassert>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include "adamz/device/linux_block_mapping_probe.h"
void D(const std::string&p){assert(mkdir(p.c_str(),0700)==0);}
void F(const std::string&p,const std::string&v){std::ofstream f(p);assert(f.good());f<<v;}
int main(){char t[]="/tmp/adamz-map-XXXXXX";char*q=mkdtemp(t);assert(q);std::string r=q;D(r+"/dm-0");D(r+"/dm-0/dm");F(r+"/dm-0/dev","253:0\n");F(r+"/dm-0/size","8\n");F(r+"/dm-0/uevent","MAJOR=253\nMINOR=0\nDEVNAME=dm-0\n");F(r+"/dm-0/dm/name","system_a\n");
 adamz::device::PartitionCatalog c;adamz::recovery::DeviceIdentity id{"Maker","Product","code","hw",true};adamz::recovery::PartitionInfo p{"system_a",4096,"unknown",false,false,"e"};assert(c.Replace(id,{p},"s").ok());auto s=c.Snapshot();assert(s.ok());adamz::device::PosixLinuxBlockMappingProbe probe(r);auto raw=probe.ReadMappings(s.value());assert(raw.ok()&&raw.value().size()==1);adamz::device::PartitionMappingVerifier v;auto verified=v.Verify(s.value(),raw.value());assert(verified.ok());auto target=probe.ResolveVerifiedMapping(verified.value()[0]);assert(target.ok());assert(target.value().canonical_device_node=="/dev/block/dm-0");assert(target.value().expected_major==253&&target.value().expected_minor==0);
 auto stale=verified.value()[0];stale.catalog_generation++;assert(!probe.ResolveVerifiedMapping(stale).ok());F(r+"/dm-0/size","9\n");assert(!probe.ResolveVerifiedMapping(verified.value()[0]).ok());unlink((r+"/dm-0/dev").c_str());unlink((r+"/dm-0/size").c_str());unlink((r+"/dm-0/uevent").c_str());unlink((r+"/dm-0/dm/name").c_str());rmdir((r+"/dm-0/dm").c_str());rmdir((r+"/dm-0").c_str());rmdir(r.c_str());}
