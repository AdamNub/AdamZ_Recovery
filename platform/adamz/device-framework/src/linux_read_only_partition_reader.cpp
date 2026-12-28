#include "adamz/device/linux_read_only_partition_reader.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>
#include <cctype>
#include <limits>
#include <string>
#include <utility>
#include <vector>
namespace adamz::device {
namespace {
constexpr std::uint32_t kMaximumReadBytes=4096;
core::Error Invalid(const std::string& m){return {core::ErrorCode::kInvalidArgument,m,"linux-read-only-partition-reader",false,false};}
core::Error Denied(const std::string& m){return {core::ErrorCode::kPreconditionFailed,m,"linux-read-only-partition-reader",false,false};}
core::Error IoFailure(const std::string& m){return {core::ErrorCode::kIoFailure,m,"linux-read-only-partition-reader",false,false};}
bool IsDirectBlockNode(const std::string& path) {
    constexpr char prefix[]="/dev/block/";
    if(path.compare(0,sizeof(prefix)-1,prefix)!=0 || path.size()<=sizeof(prefix)-1 || path.size()>4096) return false;
    const std::string leaf=path.substr(sizeof(prefix)-1);
    if(leaf.find('/')!=std::string::npos || leaf=="." || leaf==".." || leaf=="by-name" || leaf=="by-uuid") return false;
    for(unsigned char ch:leaf) if(!(std::isalnum(ch)||ch=='_'||ch=='-'||ch=='.')) return false;
    return true;
}
} // namespace
core::Result<std::vector<std::uint8_t>> PosixReadOnlyPartitionRegionReader::Read(
 const std::string& opaque_target_reference,std::uint64_t byte_offset,std::uint32_t byte_length) {
    if(opaque_target_reference.empty()||opaque_target_reference.size()>256)
        return core::Result<std::vector<std::uint8_t>>::Failure(Invalid("Opaque target reference is empty or oversized."));
    if(byte_length==0||byte_length>kMaximumReadBytes)
        return core::Result<std::vector<std::uint8_t>>::Failure(Invalid("Read length must be between 1 and 4096 bytes."));
    auto resolved=resolver_.Resolve(opaque_target_reference);
    if(!resolved.ok()) return core::Result<std::vector<std::uint8_t>>::Failure(resolved.error());
    const auto& target=resolved.value();
    if(!IsDirectBlockNode(target.canonical_device_node)||target.expected_size_bytes==0)
        return core::Result<std::vector<std::uint8_t>>::Failure(Denied("Resolver must return a direct /dev/block child and valid capacity."));
    if(byte_offset>target.expected_size_bytes||byte_length>target.expected_size_bytes-byte_offset)
        return core::Result<std::vector<std::uint8_t>>::Failure(Denied("Requested region exceeds verified block-device capacity."));
    if(byte_offset>static_cast<std::uint64_t>(std::numeric_limits<off_t>::max()))
        return core::Result<std::vector<std::uint8_t>>::Failure(Invalid("Offset cannot be represented by off_t."));
    const int dev_fd=open("/dev",O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(dev_fd<0) return core::Result<std::vector<std::uint8_t>>::Failure(IoFailure("Unable to open /dev directory."));
    const int block_fd=openat(dev_fd,"block",O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    close(dev_fd);
    if(block_fd<0) return core::Result<std::vector<std::uint8_t>>::Failure(IoFailure("Unable to open /dev/block without following symlinks."));
    const std::string leaf=target.canonical_device_node.substr(sizeof("/dev/block/")-1);
    const int fd=openat(block_fd,leaf.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    close(block_fd);
    if(fd<0) return core::Result<std::vector<std::uint8_t>>::Failure(IoFailure("Unable to open verified block node read-only."));
    struct stat info{};
    if(fstat(fd,&info)!=0){close(fd);return core::Result<std::vector<std::uint8_t>>::Failure(IoFailure("Unable to inspect opened block node."));}
    if(!S_ISBLK(info.st_mode)||major(info.st_rdev)!=target.expected_major||minor(info.st_rdev)!=target.expected_minor){
        close(fd);return core::Result<std::vector<std::uint8_t>>::Failure(Denied("Opened node is not the exact verified block device."));
    }
    std::uint64_t actual_size=0;
    if(ioctl(fd,BLKGETSIZE64,&actual_size)!=0){close(fd);return core::Result<std::vector<std::uint8_t>>::Failure(IoFailure("Unable to query block-device capacity."));}
    if(actual_size!=target.expected_size_bytes||byte_offset>actual_size||byte_length>actual_size-byte_offset){
        close(fd);return core::Result<std::vector<std::uint8_t>>::Failure(Denied("Block-device capacity changed or mismatches verified mapping."));
    }
    std::vector<std::uint8_t> bytes(byte_length);std::size_t completed=0;
    while(completed<bytes.size()){
        const auto current=byte_offset+static_cast<std::uint64_t>(completed);
        if(current>static_cast<std::uint64_t>(std::numeric_limits<off_t>::max())){
            close(fd);return core::Result<std::vector<std::uint8_t>>::Failure(Invalid("Read offset overflow."));
        }
        const ssize_t count=pread(fd,bytes.data()+completed,bytes.size()-completed,static_cast<off_t>(current));
        if(count<0&&errno==EINTR) continue;
        if(count<=0){close(fd);return core::Result<std::vector<std::uint8_t>>::Failure(IoFailure(count==0?"Unexpected end of block device.":"Read-only block-device read failed."));}
        completed+=static_cast<std::size_t>(count);
    }
    close(fd);
    return core::Result<std::vector<std::uint8_t>>::Success(std::move(bytes));
}
} // namespace adamz::device
