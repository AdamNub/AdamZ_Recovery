#include "adamz/diagnostics/posix_rom_diagnostics_install_id_provisioner.h"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>
namespace adamz::diagnostics {
namespace {
constexpr char kLockName[] = ".adamz-install-id.lock";
bool WriteAll(int fd, const char* data, std::size_t size) {
    std::size_t done=0;
    while(done<size){ssize_t n=write(fd,data+done,size-done);if(n<0&&errno==EINTR)continue;if(n<=0)return false;done+=static_cast<std::size_t>(n);}
    return true;
}
bool ReadExistingId(int dirfd,const std::string& name,uid_t owner,std::string* value,struct stat* metadata) {
    int fd=openat(dirfd,name.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW);if(fd<0)return false;
    struct stat st{};bool ok=fstat(fd,&st)==0&&S_ISREG(st.st_mode)&&st.st_uid==owner&&st.st_nlink==1&&(st.st_mode&0077)==0&&st.st_size==37;
    std::array<char,38> data{};std::size_t used=0;
    while(ok&&used<static_cast<std::size_t>(st.st_size)){ssize_t n=read(fd,data.data()+used,static_cast<std::size_t>(st.st_size)-used);if(n<0&&errno==EINTR)continue;if(n<=0){ok=false;break;}used+=static_cast<std::size_t>(n);}
    if(close(fd)!=0)ok=false;
    if(!ok||used!=37||data[36]!='\n')return false;
    value->assign(data.data(),36);
    if(metadata)*metadata=st;
    return true;
}
bool MakeUuid(std::string* output) {
    if(!output)return false;std::array<std::uint8_t,16> b{};std::size_t done=0;
    while(done<b.size()){ssize_t n=getrandom(b.data()+done,b.size()-done,0);if(n<0&&errno==EINTR)continue;if(n<=0)return false;done+=static_cast<std::size_t>(n);}
    b[6]=static_cast<std::uint8_t>((b[6]&0x0fU)|0x40U);b[8]=static_cast<std::uint8_t>((b[8]&0x3fU)|0x80U);
    char text[37]{};
    std::snprintf(text,sizeof(text),"%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        b[0],b[1],b[2],b[3],b[4],b[5],b[6],b[7],b[8],b[9],b[10],b[11],b[12],b[13],b[14],b[15]);
    *output=text;return output->size()==36;
}
bool ValidFilename(const std::string& n) {
    if(n.empty()||n.size()>64||n=="."||n=="..")return false;
    for(unsigned char c:n)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'))return false;
    return true;
}
}
bool PosixRomDiagnosticsInstallIdProvisioner::ProvisionNewInstall(
    const std::string& directory,const std::string& filename,uid_t expected_directory_owner,
    uid_t file_owner,gid_t file_group,const std::string& expected_previous_id,std::string* new_install_id) {
    if(!new_install_id||directory.empty()||!ValidFilename(filename)||filename==kLockName)return false;
    new_install_id->clear();
    int dirfd=open(directory.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);if(dirfd<0)return false;
    struct stat dst{};bool ok=fstat(dirfd,&dst)==0&&S_ISDIR(dst.st_mode)&&dst.st_uid==expected_directory_owner&&(dst.st_mode&0022)==0;
    if(!ok){close(dirfd);return false;}
    int lockfd=openat(dirfd,kLockName,O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW,0600);
    if(lockfd<0){close(dirfd);return false;}
    struct stat lst{};
    if(fstat(lockfd,&lst)==0&&lst.st_uid!=expected_directory_owner){
        if(fchown(lockfd,expected_directory_owner,dst.st_gid)!=0||fchmod(lockfd,0600)!=0)ok=false;
    }
    ok=ok&&fstat(lockfd,&lst)==0&&S_ISREG(lst.st_mode)&&lst.st_uid==expected_directory_owner&&lst.st_nlink==1&&(lst.st_mode&0077)==0;
    if(ok&&flock(lockfd,LOCK_EX)!=0)ok=false;
    std::string existing;struct stat existing_st{};bool exists=false;
    if(ok){
        if(fstatat(dirfd,filename.c_str(),&existing_st,AT_SYMLINK_NOFOLLOW)==0){
            exists=true;ok=ReadExistingId(dirfd,filename,file_owner,&existing,&existing_st)&&!expected_previous_id.empty()&&existing==expected_previous_id;
        }else if(errno!=ENOENT)ok=false;
        else ok=expected_previous_id.empty();
    }
    std::string generated;if(ok)ok=MakeUuid(&generated);
    const std::string temp=".adamz-install-id.tmp-"+generated;int tempfd=-1;
    if(ok){tempfd=openat(dirfd,temp.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);ok=tempfd>=0;}
    if(ok)ok=fchown(tempfd,file_owner,file_group)==0&&fchmod(tempfd,0600)==0&&WriteAll(tempfd,generated.data(),generated.size())&&WriteAll(tempfd,"\n",1)&&fdatasync(tempfd)==0;
    struct stat temp_st{};
    if(ok)ok=fstat(tempfd,&temp_st)==0&&S_ISREG(temp_st.st_mode)&&temp_st.st_uid==file_owner&&temp_st.st_gid==file_group&&temp_st.st_nlink==1&&(temp_st.st_mode&0077)==0&&temp_st.st_size==37;
    if(tempfd>=0&&close(tempfd)!=0)ok=false;
    if(ok&&exists){
        struct stat current{};
        ok=fstatat(dirfd,filename.c_str(),&current,AT_SYMLINK_NOFOLLOW)==0&&current.st_dev==existing_st.st_dev&&current.st_ino==existing_st.st_ino&&renameat(dirfd,temp.c_str(),dirfd,filename.c_str())==0;
    }else if(ok){
        ok=linkat(dirfd,temp.c_str(),dirfd,filename.c_str(),0)==0;
        if(ok&&unlinkat(dirfd,temp.c_str(),0)!=0)ok=false;
    }
    if(ok)ok=fsync(dirfd)==0;
    // adamz-audit-allow: SA-SYS-001 reason=best-effort temp install-id cleanup after failed provision
    if(!ok)(void)unlinkat(dirfd,temp.c_str(),0);
    if(ok)*new_install_id=generated;
    (void)flock(lockfd,LOCK_UN);close(lockfd);close(dirfd);return ok;
}
} // namespace adamz::diagnostics
