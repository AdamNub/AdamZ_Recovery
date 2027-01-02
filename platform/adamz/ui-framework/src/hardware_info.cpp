#include "adamz/ui/hardware_info.h"

#include <algorithm>
#include <cstdio>
#include <utility>
#include <iomanip>
#include <locale>
#include <sstream>

namespace adamz::ui {
namespace {

std::string SafeValueOrUnknown(const std::string& value) {
    if (value.empty()) return "Unknown";
    constexpr std::size_t kMaxDisplayValueBytes = 128;
    std::string safe;
    safe.reserve(std::min(value.size(), kMaxDisplayValueBytes));
    for (unsigned char c : value) {
        if (safe.size() >= kMaxDisplayValueBytes) break;
        // Replace controls instead of allowing terminal/UI control sequences
        // from device-tree, sysfs, or profile-provided identity strings.
        safe.push_back((c < 0x20 || c == 0x7f) ? ' ' : static_cast<char>(c));
    }
    return safe.empty() ? "Unknown" : safe;
}

std::string FormatTenthsCelsius(int tenths_c) {
    const bool negative = tenths_c < 0;
    const int abs_val = negative ? -tenths_c : tenths_c;
    std::ostringstream out;
    out.imbue(std::locale::classic());
    if (negative) out << '-';
    out << (abs_val / 10) << '.' << (abs_val % 10) << " C";
    return out.str();
}

std::string FormatPercent(std::uint64_t part, std::uint64_t total) {
    if (total == 0 || part > total) return "Unknown";
    const double pct = (static_cast<double>(part) * 100.0) / static_cast<double>(total);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f%%", pct);
    return buf;
}

}  // namespace

std::string FormatByteSize(std::uint64_t bytes) {
    static constexpr const char* kUnits[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    if (bytes < 1024) {
        return std::to_string(bytes) + " B";
    }
    double value = static_cast<double>(bytes);
    std::size_t unit = 0;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        ++unit;
    }
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%.2f %s", value, kUnits[unit]);
    return buf;
}

const char* SlotSchemeToString(device::SlotScheme scheme) noexcept {
    switch (scheme) {
        case device::SlotScheme::kNonA: return "Non-A/B";
        case device::SlotScheme::kAb: return "A/B";
        case device::SlotScheme::kVirtualAb: return "Virtual A/B";
        case device::SlotScheme::kMultiSlot: return "Multi-slot";
    }
    return "Unknown";
}

const char* BatteryHealthToString(BatteryHealth health) noexcept {
    switch (health) {
        case BatteryHealth::kUnknown: return "Unknown";
        case BatteryHealth::kGood: return "Good";
        case BatteryHealth::kOverheat: return "Overheat";
        case BatteryHealth::kDead: return "Dead";
        case BatteryHealth::kOverVoltage: return "Over-voltage";
        case BatteryHealth::kCold: return "Cold";
    }
    return "Unknown";
}

HardwareInfoView HardwareInfoPresenter::Build(
    const std::optional<device::DeviceInspectionReport>& device_report,
    const std::optional<BatterySnapshot>& battery,
    const std::optional<MemorySnapshot>& memory,
    const std::optional<StorageSummarySnapshot>& storage,
    const std::optional<DisplaySnapshot>& display) const {
    HardwareInfoView view;

    HardwareInfoSection device_section{"device", "Device", {}};
    if (device_report.has_value()) {
        const auto& report = *device_report;
        view.identity_verified = report.identity_verified;
        if (!report.product.empty()) {
            view.headline = SafeValueOrUnknown(report.product);
        } else if (!report.codename.empty()) {
            view.headline = SafeValueOrUnknown(report.codename);
        } else {
            view.headline = "Unknown Device";
        }
        device_section.rows.push_back({"Manufacturer", SafeValueOrUnknown(report.manufacturer)});
        device_section.rows.push_back({"Product", SafeValueOrUnknown(report.product)});
        device_section.rows.push_back({"Codename", SafeValueOrUnknown(report.codename)});
        device_section.rows.push_back({"Hardware ID", SafeValueOrUnknown(report.hardware_id)});
        device_section.rows.push_back(
            {"Identity", report.identity_verified ? "Verified" : "Unverified"});
        device_section.rows.push_back({"Slot Scheme", SlotSchemeToString(report.slot_scheme)});
        device_section.rows.push_back({"Active Slot", SafeValueOrUnknown(report.active_slot)});
        device_section.rows.push_back(
            {"Partitions", std::to_string(report.partitions.size())});
    } else {
        view.headline = "Unknown Device";
        device_section.rows.push_back({"Identity", "Unavailable"});
    }
    view.sections.push_back(std::move(device_section));

    HardwareInfoSection battery_section{"battery", "Battery", {}};
    if (battery.has_value() && battery->present) {
        if (battery->percent >= 0 && battery->percent <= 100) {
            battery_section.rows.push_back(
                {"Level", std::to_string(battery->percent) + "%"});
        } else {
            battery_section.rows.push_back({"Level", "Unknown"});
        }
        battery_section.rows.push_back(
            {"Charging", battery->charging ? "Yes" : "No"});
        battery_section.rows.push_back(
            {"Health", BatteryHealthToString(battery->health)});
        if (battery->temperature_known) {
            battery_section.rows.push_back(
                {"Temperature", FormatTenthsCelsius(battery->temperature_tenths_c)});
        } else {
            battery_section.rows.push_back({"Temperature", "Unknown"});
        }
        if (battery->voltage_mv > 0) {
            battery_section.rows.push_back(
                {"Voltage", std::to_string(battery->voltage_mv) + " mV"});
        }
    } else {
        battery_section.rows.push_back({"Status", "Unavailable"});
    }
    view.sections.push_back(std::move(battery_section));

    HardwareInfoSection memory_section{"memory", "Memory", {}};
    if (memory.has_value() && memory->total_bytes > 0 &&
        memory->available_bytes <= memory->total_bytes) {
        memory_section.rows.push_back({"Total", FormatByteSize(memory->total_bytes)});
        memory_section.rows.push_back({"Available", FormatByteSize(memory->available_bytes)});
        memory_section.rows.push_back(
            {"Used", FormatPercent(memory->total_bytes - memory->available_bytes,
                                   memory->total_bytes)});
    } else {
        memory_section.rows.push_back({"Status", "Unavailable"});
    }
    view.sections.push_back(std::move(memory_section));

    HardwareInfoSection storage_section{"storage", "Storage", {}};
    if (storage.has_value() && storage->total_bytes > 0 &&
        storage->free_bytes <= storage->total_bytes) {
        storage_section.rows.push_back({"Total", FormatByteSize(storage->total_bytes)});
        storage_section.rows.push_back({"Free", FormatByteSize(storage->free_bytes)});
        storage_section.rows.push_back(
            {"Used", FormatPercent(storage->total_bytes - storage->free_bytes,
                                   storage->total_bytes)});
    } else {
        storage_section.rows.push_back({"Status", "Unavailable"});
    }
    view.sections.push_back(std::move(storage_section));

    HardwareInfoSection display_section{"display", "Display", {}};
    if (display.has_value() && display->width_px > 0 && display->height_px > 0) {
        display_section.rows.push_back(
            {"Resolution", std::to_string(display->width_px) + "x" +
                               std::to_string(display->height_px)});
        if (display->density_dpi > 0) {
            display_section.rows.push_back(
                {"Density", std::to_string(display->density_dpi) + " dpi"});
        }
        if (display->refresh_hz > 0) {
            display_section.rows.push_back(
                {"Refresh Rate", std::to_string(display->refresh_hz) + " Hz"});
        }
    } else {
        display_section.rows.push_back({"Status", "Unavailable"});
    }
    view.sections.push_back(std::move(display_section));

    return view;
}

}  // namespace adamz::ui
