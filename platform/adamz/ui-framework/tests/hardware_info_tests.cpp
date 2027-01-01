#include "adamz/ui/hardware_info.h"

#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>

using namespace adamz;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

std::string FindRow(const ui::HardwareInfoSection& section, const std::string& label) {
    for (const auto& row : section.rows) {
        if (row.label == label) return row.value;
    }
    return {};
}

}  // namespace

int main() {
    Check(ui::FormatByteSize(512) == "512 B", "bytes formatting");
    Check(ui::FormatByteSize(2048) == "2.00 KiB", "KiB formatting");
    Check(ui::FormatByteSize(5ULL * 1024 * 1024) == "5.00 MiB", "MiB formatting");
    Check(ui::FormatByteSize(4ULL * 1024 * 1024 * 1024) == "4.00 GiB", "GiB formatting");

    ui::HardwareInfoPresenter presenter;

    // Missing sensors report unavailable safely rather than inventing data.
    auto empty_view = presenter.Build(std::nullopt, std::nullopt, std::nullopt,
                                      std::nullopt, std::nullopt);
    Check(!empty_view.identity_verified, "missing report is unverified");
    Check(empty_view.headline == "Unknown Device", "missing report headline");
    Check(empty_view.sections.size() == 5, "all five sections always returned");
    Check(FindRow(empty_view.sections[1], "Status") == "Unavailable", "battery unavailable");
    Check(FindRow(empty_view.sections[2], "Status") == "Unavailable", "memory unavailable");
    Check(FindRow(empty_view.sections[3], "Status") == "Unavailable", "storage unavailable");
    Check(FindRow(empty_view.sections[4], "Status") == "Unavailable", "display unavailable");

    // Populated snapshots render cleanly.
    device::DeviceInspectionReport report;
    report.manufacturer = "Realme";
    report.product = "Sample Device";
    report.codename = "nashc";
    report.hardware_id = "realme/nashc";
    report.identity_verified = true;
    report.slot_scheme = device::SlotScheme::kVirtualAb;
    report.active_slot = "a";
    report.partitions = {{"boot_a", 67108864, "raw", false, false},
                         {"userdata", 1000000000, "f2fs", true, true}};

    ui::BatterySnapshot battery;
    battery.present = true;
    battery.percent = 84;
    battery.charging = true;
    battery.temperature_tenths_c = 315;
    battery.temperature_known = true;
    battery.voltage_mv = 4180;
    battery.health = ui::BatteryHealth::kGood;

    ui::MemorySnapshot memory{8ULL * 1024 * 1024 * 1024, 2ULL * 1024 * 1024 * 1024};
    ui::StorageSummarySnapshot storage{128ULL * 1024 * 1024 * 1024, 64ULL * 1024 * 1024 * 1024};
    ui::DisplaySnapshot display{1080, 2400, 420, 90};

    auto view = presenter.Build(report, battery, memory, storage, display);
    Check(view.identity_verified, "verified identity surfaced");
    Check(view.headline == "Sample Device", "product used as headline");
    Check(FindRow(view.sections[0], "Slot Scheme") == "Virtual A/B", "slot scheme label");
    Check(FindRow(view.sections[0], "Partitions") == "2", "partition count");
    Check(FindRow(view.sections[1], "Level") == "84%", "battery level");
    Check(FindRow(view.sections[1], "Temperature") == "31.5 C", "battery temp");
    Check(FindRow(view.sections[2], "Used") == "75.0%", "memory usage pct");
    Check(FindRow(view.sections[3], "Used") == "50.0%", "storage usage pct");
    Check(FindRow(view.sections[4], "Resolution") == "1080x2400", "display resolution");

    device::DeviceInspectionReport hostile_report;
    hostile_report.product = "Device\\nInjected";
    hostile_report.manufacturer = std::string(300, 'X');
    auto sanitized_view = presenter.Build(hostile_report, std::nullopt, std::nullopt,
                                          std::nullopt, std::nullopt);
    Check(sanitized_view.headline.find('\\n') == std::string::npos,
          "device headline control characters removed");
    Check(FindRow(sanitized_view.sections[0], "Manufacturer").size() == 128,
          "device identity display values are bounded");

    // Contradictory available > total fails closed to Unavailable.
    ui::MemorySnapshot bad_mem{1024, 2048};
    auto bad_view = presenter.Build(std::nullopt, std::nullopt, bad_mem,
                                    std::nullopt, std::nullopt);
    Check(FindRow(bad_view.sections[2], "Status") == "Unavailable",
          "contradictory memory snapshot rejected");

    // Out-of-range battery percentage renders Unknown.
    ui::BatterySnapshot bad_bat;
    bad_bat.present = true;
    bad_bat.percent = 150;
    auto bad_bat_view = presenter.Build(std::nullopt, bad_bat, std::nullopt,
                                        std::nullopt, std::nullopt);
    Check(FindRow(bad_bat_view.sections[1], "Level") == "Unknown",
          "invalid battery percent rendered as unknown");

    std::cout << "All hardware info tests passed\n";
    return 0;
}
