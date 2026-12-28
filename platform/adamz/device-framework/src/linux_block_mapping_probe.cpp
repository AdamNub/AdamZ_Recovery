#include "adamz/device/linux_block_mapping_probe.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <set>
#include <sys/stat.h>
namespace adamz::device { namespace {
core::Error Err(core::ErrorCode c,const std::string&m){return {c,m,"linux-block-mapping-probe",false,false};}
bool Safe(const std::string&s){if(s.empty()||s.size()>128||s=="."||s==".."||s.find('/')!=std::string::npos)return false;for(unsigned char c:s)if(!(std::isalnum(c)||c=='_'||c=='-'||c=='.'))return false;return true;}
core::Result<std::string> Read(int d,const char*n){int f=openat(d,n,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);if(f<0)return core::Result<std::string>::Failure(Err(core::ErrorCode::kIoFailure,std::string("open sysfs ")+n));std::string s;char b[256];for(;;){ssize_t z=read(f,b,sizeof(b));if(z<0){close(f);return core::Result<std::string>::Failure(Err(core::ErrorCode::kIoFailure,std::string("read sysfs ")+n));}if(!z)break;if(s.size()+z>4096){close(f);return core::Result<std::string>::Failure(Err(core::ErrorCode::kInvalidArgument,"sysfs attribute too large"));}s.append(b,z);}close(f);while(!s.empty()&&(s.back()=='\n'||s.back()=='\r'||s.back()==' '))s.pop_back();return core::Result<std::string>::Success(s);}
bool Pair(const std::string&s,std::uint32_t&a,std::uint32_t&b){auto p=s.find(':');if(p==s.npos)return false;try{auto x=std::stoull(s.substr(0,p)),y=std::stoull(s.substr(p+1));if(x>UINT32_MAX||y>UINT32_MAX||(x==0&&y==0))return false;a=x;b=y;return true;}catch(...){return false;}}
bool Size(const std::string&s,std::uint64_t&v){try{if(s.empty()||s.find_first_not_of("0123456789")!=s.npos)return false;auto n=std::stoull(s);if(!n||n>UINT64_MAX/512)return false;v=n*512;return true;}catch(...){return false;}}
core::Result<std::string> Key(int d,const std::string&key){auto u=Read(d,"uevent");if(!u.ok())return core::Result<std::string>::Failure(u.error());std::string pre=key+"=",found;std::size_t p=0;while(p<=u.value().size()){auto e=u.value().find('\n',p);auto line=u.value().substr(p,e==u.value().npos?u.value().npos:e-p);if(line.compare(0,pre.size(),pre)==0){if(!found.empty())return core::Result<std::string>::Failure(Err(core::ErrorCode::kInvalidArgument,"duplicate uevent field"));found=line.substr(pre.size());}if(e==u.value().npos)break;p=e+1;}return core::Result<std::string>::Success(found);}
core::Result<bool> Add(int d,std::vector<PosixLinuxBlockMappingProbe::Record>& out){auto dev=Read(d,"dev"),sz=Read(d,"size"),dn=Key(d,"DEVNAME"),pn=Key(d,"PARTNAME");if(!dev.ok())return core::Result<bool>::Failure(dev.error());if(!sz.ok())return core::Result<bool>::Failure(sz.error());if(!dn.ok())return core::Result<bool>::Failure(dn.error());if(!pn.ok())return core::Result<bool>::Failure(pn.error());std::uint32_t ma=0,mi=0;std::uint64_t bytes=0;if(!Pair(dev.value(),ma,mi)||!Size(sz.value(),bytes)||!Safe(dn.value()))return core::Result<bool>::Failure(Err(core::ErrorCode::kInvalidArgument,"invalid dev, size or DEVNAME"));std::string logical=pn.value();if(logical.empty()){int dm=openat(d,"dm",O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);if(dm>=0){auto n=Read(dm,"name");close(dm);if(!n.ok())return core::Result<bool>::Failure(n.error());logical=n.value();}else if(errno!=ENOENT)return core::Result<bool>::Failure(Err(core::ErrorCode::kIoFailure,"cannot inspect device-mapper metadata"));}if(logical.empty())return core::Result<bool>::Success(false);if(!Safe(logical))return core::Result<bool>::Failure(Err(core::ErrorCode::kInvalidArgument,"unsafe logical block name"));out.push_back({logical,dn.value(),ma,mi,bytes});return core::Result<bool>::Success(true);}
}
core::Result<std::vector<PosixLinuxBlockMappingProbe::Record>> PosixLinuxBlockMappingProbe::Scan() const{
 int root=open(root_.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);if(root<0)return core::Result<std::vector<Record>>::Failure(Err(core::ErrorCode::kIoFailure,"cannot open sysfs block root"));int cp=dup(root);DIR* dir=cp<0?nullptr:fdopendir(cp);if(!dir){if(cp>=0)close(cp);close(root);return core::Result<std::vector<Record>>::Failure(Err(core::ErrorCode::kIoFailure,"cannot enumerate sysfs block root"));}
 std::vector<Record> out;std::size_t count=0;int re=0;
 while(true){errno=0;dirent* e=readdir(dir);if(!e){re=errno;break;}std::string name=e->d_name;if(!Safe(name))continue;if(++count>4096){closedir(dir);close(root);return core::Result<std::vector<Record>>::Failure(Err(core::ErrorCode::kInvalidArgument,"sysfs entry limit exceeded"));}
 // /sys/block top-level entries are kernel-owned symlinks.
 int d=openat(root,name.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);if(d<0){closedir(dir);close(root);return core::Result<std::vector<Record>>::Failure(Err(core::ErrorCode::kIoFailure,"cannot open sysfs block entry"));}
 auto a=Add(d,out);if(!a.ok()){close(d);closedir(dir);close(root);return core::Result<std::vector<Record>>::Failure(a.error());}
 int cc=dup(d);DIR* children=cc<0?nullptr:fdopendir(cc);if(!children){if(cc>=0)close(cc);close(d);closedir(dir);close(root);return core::Result<std::vector<Record>>::Failure(Err(core::ErrorCode::kIoFailure,"cannot enumerate sysfs partitions"));}
 while(true){errno=0;dirent*c=readdir(children);if(!c){if(errno)re=errno;break;}std::string cn=c->d_name;if(!Safe(cn))continue;if(++count>4096){closedir(children);close(d);closedir(dir);close(root);return core::Result<std::vector<Record>>::Failure(Err(core::ErrorCode::kInvalidArgument,"sysfs entry limit exceeded"));}struct stat st{};if(fstatat(d,cn.c_str(),&st,AT_SYMLINK_NOFOLLOW)!=0){re=errno;break;}if(!S_ISDIR(st.st_mode))continue;int p=openat(d,cn.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);if(p<0){re=errno;break;}auto x=Add(p,out);close(p);if(!x.ok()){closedir(children);close(d);closedir(dir);close(root);return core::Result<std::vector<Record>>::Failure(x.error());}}
 closedir(children);close(d);if(re){closedir(dir);close(root);return core::Result<std::vector<Record>>::Failure(Err(core::ErrorCode::kIoFailure,"sysfs enumeration failed"));}
 }
 closedir(dir);close(root);if(re)return core::Result<std::vector<Record>>::Failure(Err(core::ErrorCode::kIoFailure,"sysfs enumeration failed"));return core::Result<std::vector<Record>>::Success(std::move(out));
}
core::Result<std::vector<PartitionMappingEvidence>> PosixLinuxBlockMappingProbe::ReadMappings(const PartitionCatalogSnapshot& c){
 if(!c.identity.verified||c.identity.hardware_id.empty()||!c.generation)return core::Result<std::vector<PartitionMappingEvidence>>::Failure(Err(core::ErrorCode::kPreconditionFailed,"verified catalog required"));
 auto scan=Scan();if(!scan.ok())return core::Result<std::vector<PartitionMappingEvidence>>::Failure(scan.error());std::vector<PartitionMappingEvidence> out;std::set<std::string> names;
 for(const auto&r:scan.value()){auto p=std::find_if(c.partitions.begin(),c.partitions.end(),[&](const auto&x){return x.logical_name==r.logical;});if(p==c.partitions.end())continue;if(p->size_bytes!=r.bytes||!names.insert(r.logical).second)return core::Result<std::vector<PartitionMappingEvidence>>::Failure(Err(core::ErrorCode::kPreconditionFailed,"live sysfs name is ambiguous or size mismatches catalog"));std::string ref="linuxblk:"+std::to_string(c.generation)+":"+std::to_string(r.major)+":"+std::to_string(r.minor);out.push_back({r.logical,c.identity.hardware_id,ref,r.bytes,c.generation,"sysfs:"+std::to_string(r.major)+":"+std::to_string(r.minor)});}
 if(out.empty())return core::Result<std::vector<PartitionMappingEvidence>>::Failure(Err(core::ErrorCode::kPreconditionFailed,"no catalog partitions matched live sysfs"));
 {std::lock_guard<std::mutex>l(mutex_);last_=std::move(scan.value());generation_=c.generation;}return core::Result<std::vector<PartitionMappingEvidence>>::Success(std::move(out));
}
core::Result<VerifiedBlockDeviceTarget> PosixLinuxBlockMappingProbe::ResolveVerifiedMapping(const VerifiedPartitionMapping&m){
 std::vector<Record> old;{std::lock_guard<std::mutex>l(mutex_);if(generation_!=m.catalog_generation)return core::Result<VerifiedBlockDeviceTarget>::Failure(Err(core::ErrorCode::kPreconditionFailed,"mapping generation expired"));old=last_;}
 auto now=Scan();if(!now.ok())return core::Result<VerifiedBlockDeviceTarget>::Failure(now.error());auto a=std::find_if(old.begin(),old.end(),[&](const auto&r){return r.logical==m.logical_name;});auto b=std::find_if(now.value().begin(),now.value().end(),[&](const auto&r){return r.logical==m.logical_name;});
 if(a==old.end()||b==now.value().end()||a->major!=b->major||a->minor!=b->minor||a->node!=b->node||a->bytes!=b->bytes||b->bytes!=m.size_bytes)return core::Result<VerifiedBlockDeviceTarget>::Failure(Err(core::ErrorCode::kPreconditionFailed,"live block mapping changed"));
 std::string ref="linuxblk:"+std::to_string(m.catalog_generation)+":"+std::to_string(b->major)+":"+std::to_string(b->minor);if(ref!=m.opaque_target_reference)return core::Result<VerifiedBlockDeviceTarget>::Failure(Err(core::ErrorCode::kPreconditionFailed,"opaque reference mismatch"));
 return core::Result<VerifiedBlockDeviceTarget>::Success({"/dev/block/"+b->node,b->major,b->minor,b->bytes});
}
}
