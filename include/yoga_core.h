#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yoga {

inline constexpr std::wstring_view kExpectedManufacturer = L"LENOVO";
inline constexpr std::wstring_view kExpectedModelPrefix = L"83ED";
inline constexpr std::wstring_view kExpectedBios = L"NHCN62WW";
inline constexpr std::wstring_view kExpectedDriverImage =
    L"\\SystemRoot\\System32\\DriverStore\\FileRepository\\"
    L"qcpmicglink8380.inf_arm64_201a62abd5050d1f\\qcpmicglink8380.sys";
inline constexpr std::wstring_view kExpectedDriverSha256 =
    L"7C7FAE2426BD1C55DC62223BE321456BF8B5AFF7DB175B9645A0E69CCD8F748B";
inline constexpr std::uint32_t kDeviceIoControlCode = 0x80092044U;
inline constexpr std::wstring_view kDevicePath = L"\\\\.\\Global\\QCOMBATTMGR";
inline constexpr std::uint32_t kRegistryStringType = 1;
inline constexpr std::uint32_t kRegistryExpandStringType = 2;
inline constexpr std::array<int, 4> kSupportedChargeCeilings = {
    40, 60, 80, 100};
inline constexpr unsigned int kFixedWindowLogicalWidth = 480;
inline constexpr unsigned int kFixedWindowLogicalHeight = 414;
inline constexpr int kTelemetryCardTop = 18;
inline constexpr int kTelemetryCardBottom = 112;
inline constexpr int kChargeCardTop = 126;
inline constexpr int kChargeCardBottom = 386;
inline constexpr int kTelemetryValueY = 36;
inline constexpr int kTelemetryMetricsY = 80;
inline constexpr int kChargeHeadingY = 142;
inline constexpr int kChargeValueY = 164;
inline constexpr int kChargeStateY = 206;
inline constexpr int kSliderY = 242;
inline constexpr int kSliderLabelsY = 278;
inline constexpr int kActionsY = 320;

struct SystemPowerStatusLayout {
    std::uint8_t ACLineStatus;
    std::uint8_t BatteryFlag;
    std::uint8_t BatteryLifePercent;
    std::uint8_t SystemStatusFlag;
    std::uint32_t BatteryLifeTime;
    std::uint32_t BatteryFullLifeTime;
};

enum class ControlSurface {
    window,
    card
};

struct WindowClientSize {
    int width = 0;
    int height = 0;
};

struct SystemBatteryStateLayout {
    std::uint8_t AcOnLine;
    std::uint8_t BatteryPresent;
    std::uint8_t Charging;
    std::uint8_t Discharging;
    std::uint8_t Spare1[3];
    std::uint8_t Tag;
    std::uint32_t MaxCapacity;
    std::uint32_t RemainingCapacity;
    std::int32_t Rate;
    std::uint32_t EstimatedTime;
    std::uint32_t DefaultAlert1;
    std::uint32_t DefaultAlert2;
};

static_assert(
    sizeof(SystemPowerStatusLayout) == 12,
    "SYSTEM_POWER_STATUS must match the Windows ABI.");
static_assert(
    sizeof(SystemBatteryStateLayout) == 32,
    "SYSTEM_BATTERY_STATE must match the Windows ABI.");

struct ChargeRequest {
    std::int32_t enabled;
    std::int32_t target_ceiling;
    std::int32_t restart_delta;
};

static_assert(sizeof(ChargeRequest) == 12, "The Qualcomm request must remain 12 bytes.");
static_assert(alignof(ChargeRequest) == 4, "The Qualcomm request uses 32-bit fields.");

struct ValidationResult {
    bool valid = false;
    std::wstring message;
};

struct PresetValues {
    int ceiling = 0;
    int hysteresis = 0;
};

ValidationResult validate_supported_charge_values(int ceiling, int hysteresis);
bool is_experimental(int ceiling, int hysteresis);
bool is_accepted_registry_string_kind(std::uint32_t kind);
std::optional<PresetValues> supported_preset_values(int ceiling);
std::optional<std::size_t> supported_preset_index(int ceiling);
std::optional<int> supported_preset_ceiling(std::size_t index);
std::optional<int> parse_positive_decimal(std::wstring_view text);
std::wstring format_decimal_one_place(double value);
std::wstring charge_limit_status(
    std::optional<int> remembered,
    int pending,
    bool writing,
    bool request_failed,
    bool persistence_failed,
    bool has_pending_selection);
ControlSurface control_surface_for_y(int top_dip);
WindowClientSize fixed_window_client_size(unsigned int dpi);
ChargeRequest make_charge_request(int ceiling, int hysteresis);
struct RefreshPlan {
    bool telemetry = false;
    bool compatibility = false;
};
RefreshPlan refresh_plan(bool explicit_refresh, bool write);

enum class BatteryState {
    unavailable,
    not_present,
    charging,
    discharging,
    idle,
    charging_and_discharging
};

struct RawTelemetry {
    std::optional<std::uint8_t> ac_line_status;
    std::optional<std::uint8_t> battery_life_percent;
    std::optional<bool> ac_on_line;
    std::optional<bool> battery_present;
    std::optional<bool> charging;
    std::optional<bool> discharging;
    std::optional<std::int32_t> rate_milliwatts;
    std::optional<std::uint32_t> remaining_milliwatt_hours;
    std::optional<std::uint32_t> estimated_seconds;
};

struct Telemetry {
    std::optional<bool> adapter_connected;
    BatteryState state = BatteryState::unavailable;
    std::optional<int> percentage;
    std::optional<double> watts;
    std::optional<double> remaining_wh;
    std::optional<std::uint32_t> runtime_seconds;
};

Telemetry normalize_telemetry(const RawTelemetry& raw);

struct CompatibilityDecision {
    bool compatible = false;
    std::wstring reason;
};

class IRegistryReader {
public:
    virtual ~IRegistryReader() = default;
    virtual std::optional<std::wstring> read_machine_string(
        std::wstring_view key,
        std::wstring_view value) = 0;
};

class IFileHasher {
public:
    virtual ~IFileHasher() = default;
    virtual std::optional<std::wstring> sha256_file(std::wstring_view path) = 0;
};

class ITelemetryProvider {
public:
    virtual ~ITelemetryProvider() = default;
    virtual Telemetry read() = 0;
};

class IDeviceWriter {
public:
    virtual ~IDeviceWriter() = default;
    virtual void write_charge_request(const ChargeRequest& request) = 0;
};

CompatibilityDecision check_compatibility(
    IRegistryReader& registry,
    IFileHasher& hasher,
    std::wstring_view windows_root);

}  // namespace yoga
