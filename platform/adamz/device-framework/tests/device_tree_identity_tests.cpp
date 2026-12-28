#include <cassert>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

#include "adamz/device/device_tree_identity.h"

namespace {

void WriteBytes(const std::string& path, const std::string& value) {
    std::ofstream output(path, std::ios::binary);
    assert(output.good());
    output.write(value.data(), static_cast<std::streamsize>(value.size()));
    output.close();
    assert(output.good());
}

}  // namespace

int main() {
    char template_path[] = "/tmp/adamz-device-tree-XXXXXX";
    char* created = mkdtemp(template_path);
    assert(created != nullptr);
    const std::string root(created);

    WriteBytes(root + "/model", std::string("Example handset\0", 16));
    WriteBytes(root + "/compatible",
               std::string("vendor,board-x\0vendor,soc-y\0arm,device\0", 40));

    adamz::device::PosixDeviceTreeIdentitySource source(root);
    auto result = source.ReadIdentityEvidence();
    assert(result.ok());
    assert(result.value().model == "Example handset");
    assert(result.value().compatible.size() == 3);
    assert(result.value().compatible[0] == "vendor,board-x");
    assert(result.value().compatible[1] == "vendor,soc-y");
    assert(result.value().compatible[2] == "arm,device");
    assert(!result.value().evidence_reference.empty());

    WriteBytes(root + "/compatible", std::string("vendor,board-x\0\0arm,device\0", 28));
    assert(!source.ReadIdentityEvidence().ok());

    WriteBytes(root + "/compatible", std::string(17000, 'x'));
    assert(!source.ReadIdentityEvidence().ok());

    unlink((root + "/model").c_str());
    unlink((root + "/compatible").c_str());
    rmdir(root.c_str());
    return 0;
}
