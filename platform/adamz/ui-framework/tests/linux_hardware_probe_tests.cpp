#include "adamz/ui/linux_hardware_probe.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace adamz::ui;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

std::string MakeTempDir() {
    const char* tmpdir = std::getenv("TMPDIR");
    std::string base = tmpdir && *tmpdir ? tmpdir : "/tmp";
    std::string tmpl = base + "/adamz-hw-probe-XXXXXX";
    std::vector<char> buf(tmpl.begin(), tmpl.end());
    buf.push_back('\0');
    char* created = mkdtemp(buf.data());
    Check(created != nullptr, "mkdtemp succeeded");
    return std::string(created);
}

void WriteFile(const std::string& path, const std::string& content) {
    std::ofstream out(path, std::ios::binary);
    Check(out.is_open(), "fixture file opened");
    out << content;
}

}  // namespace

int main() {
    const std::string root = MakeTempDir();
    const std::string ps_dir = root + "/power_supply";
    const std::string usb_dir = ps_dir + "/usb";
    const std::string bat_dir = ps_dir + "/battery";
    const std::string mem_path = root + "/meminfo";
    const std::string bad_mem_path = root + "/bad_meminfo";
    const std::string sym_mem_path = root + "/sym_meminfo";

    Check(mkdir(ps_dir.c_str(), 0700) == 0, "mkdir ps_dir");
    Check(mkdir(usb_dir.c_str(), 0700) == 0, "mkdir usb_dir");
    Check(mkdir(bat_dir.c_str(), 0700) == 0, "mkdir bat_dir");

    WriteFile(usb_dir + "/type", "USB\n");
    WriteFile(bat_dir + "/type", "Battery\n");
    WriteFile(bat_dir + "/present", "1\n");
    WriteFile(bat_dir + "/capacity", "77\n");
    WriteFile(bat_dir + "/status", "Charging\n");
    WriteFile(bat_dir + "/temp", "325\n");
    WriteFile(bat_dir + "/voltage_now", "4150000\n");
    WriteFile(bat_dir + "/health", "Good\n");

    auto bat = ReadLinuxBatterySnapshot(ps_dir);
    Check(bat.has_value(), "battery fixture read");
    Check(bat->present && bat->percent == 77 && bat->charging, "battery core fields");
    Check(bat->temperature_known && bat->temperature_tenths_c == 325, "battery temp parsed");
    Check(bat->voltage_mv == 4150, "voltage converted from uV to mV");
    Check(bat->health == BatteryHealth::kGood, "battery health parsed");

    Check(!ReadLinuxBatterySnapshot(root + "/missing").has_value(), "missing ps dir returns nullopt");
    const std::string external_dir = root + "/external";
    const std::string symlink_supply = root + "/symlink_supply";
    const std::string link_only_supply = root + "/link_only_supply";
    Check(mkdir(external_dir.c_str(), 0700) == 0, "mkdir external battery target");
    WriteFile(external_dir + "/type", "Battery\\n");
    Check(symlink(external_dir.c_str(), symlink_supply.c_str()) == 0,
          "create battery root symlink");
    Check(mkdir(link_only_supply.c_str(), 0700) == 0, "mkdir link-only supply");
    Check(symlink(external_dir.c_str(), (link_only_supply + "/battery").c_str()) == 0,
          "create child battery symlink");
    Check(!ReadLinuxBatterySnapshot(link_only_supply).has_value(),
          "symlink battery directory rejected");
    Check(!ReadLinuxBatterySnapshot(symlink_supply).has_value(),
          "symlink power-supply root rejected");

    WriteFile(mem_path,
              "MemTotal:        8000000 kB\n"
              "MemFree:         1000000 kB\n"
              "MemAvailable:    3500000 kB\n");
    auto mem = ReadLinuxMemorySnapshot(mem_path);
    Check(mem.has_value() && mem->total_bytes == 8000000ULL * 1024ULL &&
              mem->available_bytes == 3500000ULL * 1024ULL,
          "meminfo parsed MemTotal and MemAvailable");

    WriteFile(bad_mem_path,
              "MemTotal:        1000 kB\n"
              "MemAvailable:    2000 kB\n");
    Check(!ReadLinuxMemorySnapshot(bad_mem_path).has_value(),
          "contradictory meminfo fails closed");

    Check(symlink(mem_path.c_str(), sym_mem_path.c_str()) == 0, "create meminfo symlink");
    Check(!ReadLinuxMemorySnapshot(sym_mem_path).has_value(),
          "symlink meminfo rejected");

    auto storage = ReadPosixStorageSummary(root);
    Check(storage.has_value() && storage->total_bytes > 0 &&
              storage->free_bytes <= storage->total_bytes,
          "statvfs storage summary valid");
    Check(!ReadPosixStorageSummary(root + "/nonexistent").has_value(),
          "missing storage path fails closed");

    // Cleanup fixture files.
    unlink(sym_mem_path.c_str());
    unlink(bad_mem_path.c_str());
    unlink(mem_path.c_str());
    unlink((bat_dir + "/health").c_str());
    unlink((bat_dir + "/voltage_now").c_str());
    unlink((bat_dir + "/temp").c_str());
    unlink((bat_dir + "/status").c_str());
    unlink((bat_dir + "/capacity").c_str());
    unlink((bat_dir + "/present").c_str());
    unlink((bat_dir + "/type").c_str());
    unlink((usb_dir + "/type").c_str());
    unlink((link_only_supply + "/battery").c_str());\n    rmdir(link_only_supply.c_str());\n    unlink(symlink_supply.c_str());\n    unlink((external_dir + "/type").c_str());\n    rmdir(external_dir.c_str());\n    rmdir(bat_dir.c_str());
    rmdir(usb_dir.c_str());
    rmdir(ps_dir.c_str());
    rmdir(root.c_str());

    std::cout << "All linux hardware probe tests passed\n";
    return 0;
}
