#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "adamz/device/device_inspection.h"

namespace adamz::ui {

enum class BatteryHealth {
    kUnknown,
    kGood,
    kOverheat,
    kDead,
    kOverVoltage,
    kCold,
};

struct BatterySnapshot {
    bool present{false};
    int percent{-1};  // 0..100 when known, -1 when unknown.
    bool charging{false};
    int temperature_tenths_c{0};
    bool temperature_known{false};
    std::uint32_t voltage_mv{0};
    BatteryHealth health{BatteryHealth::kUnknown};
};

struct MemorySnapshot {
    std::uint64_t total_bytes{0};
    std::uint64_t available_bytes{0};
};

struct DisplaySnapshot {
    std::uint32_t width_px{0};
    std::uint32_t height_px{0};
    std::uint32_t density_dpi{0};
    std::uint32_t refresh_hz{0};
};

struct StorageSummarySnapshot {
    std::uint64_t total_bytes{0};
    std::uint64_t free_bytes{0};
};

struct HardwareInfoRow {
    std::string label;
    std::string value;
};

struct HardwareInfoSection {
    std::string id;
    std::string title;
    std::vector<HardwareInfoRow> rows;
};

struct HardwareInfoView {
    std::string headline;
    bool identity_verified{false};
    std::vector<HardwareInfoSection> sections;
};

// Formats byte counts cleanly using binary units (B, KiB, MiB, GiB, TiB).
std::string FormatByteSize(std::uint64_t bytes);

const char* SlotSchemeToString(device::SlotScheme scheme) noexcept;
const char* BatteryHealthToString(BatteryHealth health) noexcept;

// Builds a sanitized, UI-neutral hardware overview without exposing raw block
// device paths or fabricating unavailable sensor metrics.
class HardwareInfoPresenter final {
public:
    HardwareInfoView Build(
        const std::optional<device::DeviceInspectionReport>& device_report,
        const std::optional<BatterySnapshot>& battery,
        const std::optional<MemorySnapshot>& memory,
        const std::optional<StorageSummarySnapshot>& storage,
        const std::optional<DisplaySnapshot>& display) const;
};

}  // namespace adamz::ui
