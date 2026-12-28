#include "adamz/device/device_tree_identity.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace adamz::device {
namespace {

constexpr std::size_t kMaxPropertyBytes = 16 * 1024;
constexpr std::size_t kMaxCompatibleEntries = 128;

core::Error IoError(const std::string& operation) {
    return {core::ErrorCode::kIoFailure,
            operation + ": " + std::strerror(errno),
            "device-tree-identity", true, false};
}

core::Error InvalidProperty(const std::string& message) {
    return {core::ErrorCode::kPreconditionFailed, message,
            "device-tree-identity", false, false};
}

core::Result<std::string> ReadProperty(int root_fd, const char* name) {
    const int fd = openat(root_fd, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        return core::Result<std::string>::Failure(
            IoError(std::string("open device-tree property ") + name));
    }
    std::string value;
    char buffer[1024];
    while (true) {
        const ssize_t count = read(fd, buffer, sizeof(buffer));
        if (count < 0) {
            const int saved_errno = errno;
            close(fd);
            errno = saved_errno;
            return core::Result<std::string>::Failure(
                IoError(std::string("read device-tree property ") + name));
        }
        if (count == 0) break;
        if (value.size() + static_cast<std::size_t>(count) > kMaxPropertyBytes) {
            close(fd);
            return core::Result<std::string>::Failure(
                InvalidProperty(std::string("device-tree property exceeds size limit: ") + name));
        }
        value.append(buffer, static_cast<std::size_t>(count));
    }
    close(fd);
    while (!value.empty() && value.back() == '\0') value.pop_back();
    if (value.empty()) {
        return core::Result<std::string>::Failure(
            InvalidProperty(std::string("empty device-tree property: ") + name));
    }
    return core::Result<std::string>::Success(std::move(value));
}

bool ValidText(const std::string& value) {
    if (value.empty() || value.size() > 1024) return false;
    for (unsigned char ch : value) {
        if (ch < 0x20 || ch == 0x7f) return false;
    }
    return true;
}

core::Result<std::vector<std::string>> ParseCompatible(const std::string& raw) {
    std::vector<std::string> values;
    std::size_t start = 0;
    while (start < raw.size()) {
        const std::size_t end = raw.find('\0', start);
        const std::string item = raw.substr(
            start, end == std::string::npos ? std::string::npos : end - start);
        if (!ValidText(item)) {
            return core::Result<std::vector<std::string>>::Failure(
                InvalidProperty("malformed device-tree compatible entry"));
        }
        values.push_back(item);
        if (values.size() > kMaxCompatibleEntries) {
            return core::Result<std::vector<std::string>>::Failure(
                InvalidProperty("too many device-tree compatible entries"));
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    if (values.empty()) {
        return core::Result<std::vector<std::string>>::Failure(
            InvalidProperty("device-tree compatible list is empty"));
    }
    return core::Result<std::vector<std::string>>::Success(std::move(values));
}

}  // namespace

core::Result<DeviceTreeIdentityEvidence>
PosixDeviceTreeIdentitySource::ReadIdentityEvidence() {
    if (device_tree_root_.empty()) {
        return core::Result<DeviceTreeIdentityEvidence>::Failure(
            InvalidProperty("device-tree root is empty"));
    }
    const int root_fd = open(device_tree_root_.c_str(),
                             O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (root_fd < 0) {
        return core::Result<DeviceTreeIdentityEvidence>::Failure(
            IoError("open device-tree root"));
    }

    auto model = ReadProperty(root_fd, "model");
    if (!model.ok()) {
        close(root_fd);
        return core::Result<DeviceTreeIdentityEvidence>::Failure(model.error());
    }
    auto compatible_raw = ReadProperty(root_fd, "compatible");
    close(root_fd);
    if (!compatible_raw.ok()) {
        return core::Result<DeviceTreeIdentityEvidence>::Failure(compatible_raw.error());
    }
    if (!ValidText(model.value())) {
        return core::Result<DeviceTreeIdentityEvidence>::Failure(
            InvalidProperty("device-tree model contains invalid text"));
    }
    auto compatible = ParseCompatible(compatible_raw.value());
    if (!compatible.ok()) {
        return core::Result<DeviceTreeIdentityEvidence>::Failure(compatible.error());
    }

    DeviceTreeIdentityEvidence evidence;
    evidence.model = std::move(model.value());
    evidence.compatible = std::move(compatible.value());
    evidence.evidence_reference = "device-tree:model+compatible";
    return core::Result<DeviceTreeIdentityEvidence>::Success(std::move(evidence));
}

}  // namespace adamz::device
