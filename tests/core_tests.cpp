#include "yoga_core.h"

#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>

namespace {

int failures = 0;

void expect(const bool condition, const std::string_view message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

class FakeRegistry final : public yoga::IRegistryReader {
public:
    std::optional<std::wstring> read_machine_string(
        const std::wstring_view key,
        const std::wstring_view value) override {
        const auto found =
            values.find(std::wstring(key) + L"|" + std::wstring(value));
        return found == values.end()
            ? std::nullopt
            : std::optional<std::wstring>{found->second};
    }

    std::unordered_map<std::wstring, std::wstring> values;
};

class FakeHasher final : public yoga::IFileHasher {
public:
    std::optional<std::wstring> sha256_file(
        const std::wstring_view path) override {
        ++calls;
        last_path = path;
        return hash;
    }

    int calls = 0;
    std::wstring last_path;
    std::optional<std::wstring> hash =
        std::wstring(yoga::kExpectedDriverSha256);
};

FakeRegistry supported_registry() {
    FakeRegistry registry;
    const std::wstring bios_key =
        L"HARDWARE\\DESCRIPTION\\System\\BIOS";
    const std::wstring driver_key =
        L"SYSTEM\\CurrentControlSet\\Services\\qcpmicglink";
    registry.values[bios_key + L"|SystemManufacturer"] = L"LENOVO";
    registry.values[bios_key + L"|SystemProductName"] = L"83ED";
    registry.values[bios_key + L"|BIOSVersion"] =
        std::wstring(yoga::kExpectedBios);
    registry.values[driver_key + L"|ImagePath"] =
        std::wstring(yoga::kExpectedDriverImage);
    return registry;
}

void test_validation_and_request() {
    expect(
        yoga::is_accepted_registry_string_kind(
            yoga::kRegistryStringType),
        "REG_SZ is accepted without changing its raw text");
    expect(
        yoga::is_accepted_registry_string_kind(
            yoga::kRegistryExpandStringType),
        "REG_EXPAND_SZ is accepted without changing its raw text");
    expect(
        !yoga::is_accepted_registry_string_kind(0),
        "REG_NONE is rejected");
    expect(
        !yoga::is_accepted_registry_string_kind(3),
        "REG_BINARY is rejected");
    expect(
        !yoga::is_accepted_registry_string_kind(7),
        "REG_MULTI_SZ is rejected");
    const auto preset40 = yoga::supported_preset_values(40);
    const auto preset60 = yoga::supported_preset_values(60);
    const auto preset80 = yoga::supported_preset_values(80);
    const auto preset100 = yoga::supported_preset_values(100);
    expect(
        preset40 && preset40->ceiling == 40 && preset40->hysteresis == 5,
        "40 preset resolves to 40/5");
    expect(
        preset60 && preset60->ceiling == 60 && preset60->hysteresis == 5,
        "60 preset resolves to 60/5");
    expect(
        preset80 && preset80->ceiling == 80 && preset80->hysteresis == 5,
        "80 baseline preset resolves to 80/5");
    expect(
        preset100
            && preset100->ceiling == 100
            && preset100->hysteresis == 5,
        "100 baseline preset resolves to 100/5");
    expect(
        !yoga::supported_preset_values(90),
        "custom values are not accepted as presets");
    expect(
        yoga::supported_preset_index(40).value_or(99)
            == std::size_t{0}
            && yoga::supported_preset_index(100).value_or(99)
            == std::size_t{3},
        "slider ceiling indexes cover first and last stops");
    expect(
        yoga::supported_preset_ceiling(1) == 60
            && yoga::supported_preset_ceiling(2) == 80,
        "slider stops resolve to middle ceilings");
    expect(
        !yoga::supported_preset_index(70)
            && !yoga::supported_preset_ceiling(4),
        "slider stops reject non-preset indexes and ceilings");
    expect(
        yoga::format_decimal_one_place(12.34) == L"12.3",
        "positive values omit a leading plus");
    expect(
        yoga::format_decimal_one_place(-12.34) == L"-12.3",
        "negative values preserve the minus sign");
    expect(
        yoga::format_decimal_one_place(0.0) == L"0.0",
        "zero remains 0.0");
    expect(
        yoga::charge_limit_status(
            std::nullopt, 80, false, false, false, false)
            == L"No limit request recorded",
        "missing remembered request has an honest status");
    expect(
        yoga::charge_limit_status(
            80, 60, false, false, false, false)
            == L"Pending: 60% — press Set limit",
        "changed slider is pending until Set limit");
    expect(
        yoga::charge_limit_status(
            80, 80, true, false, false, false)
            == L"Setting 80%…",
        "synchronous request reports Setting");
    expect(
        yoga::charge_limit_status(
            80, 60, false, false, false, true)
            == L"Pending: 60% — press Set limit",
        "pending state is distinct from remembered state");
    expect(
        yoga::charge_limit_status(
            80, 80, false, false, false, false)
            == L"Last successful request • no firmware readback",
        "successful save shows remembered limit without Pending");
    expect(
        yoga::charge_limit_status(
            80, 80, false, true, false, false)
            == L"Last successful request unchanged",
        "failed write reports unchanged remembered state");
    expect(
        yoga::charge_limit_status(
            std::nullopt, 60, false, true, false, false)
            == L"No limit request recorded",
        "failed first write does not invent a remembered request");
    expect(
        yoga::charge_limit_status(
            std::nullopt, 60, false, false, false, true)
            == L"Selected: 60% — press Set limit",
        "first-use movement has explicit selected feedback");
    expect(
        yoga::charge_limit_status(
            60, 60, false, false, true, false)
            == L"Requested 60% this session — settings could not be saved",
        "persistence failure keeps successful request in session");
    const auto timer_refresh =
        yoga::refresh_plan(false, false);
    expect(
        timer_refresh.telemetry && !timer_refresh.compatibility,
        "timer refresh reads telemetry without hashing compatibility");
    const auto explicit_refresh =
        yoga::refresh_plan(true, false);
    expect(
        explicit_refresh.telemetry && explicit_refresh.compatibility,
        "explicit refresh reads telemetry and compatibility once");
    const auto write_refresh =
        yoga::refresh_plan(false, true);
    expect(
        !write_refresh.telemetry && write_refresh.compatibility,
        "write refresh checks compatibility exactly once without telemetry");
    expect(
        yoga::control_surface_for_y(yoga::kTelemetryValueY)
            == yoga::ControlSurface::card
            && yoga::control_surface_for_y(yoga::kChargeStateY)
            == yoga::ControlSurface::card,
        "static text in both cards uses card background");
    expect(
        yoga::control_surface_for_y(12)
            == yoga::ControlSurface::window
            &&             yoga::control_surface_for_y(410)
            == yoga::ControlSurface::window,
        "static text outside cards uses window background");
    expect(
        yoga::fixed_window_client_size(96).width == 480
            && yoga::fixed_window_client_size(96).height == 414,
        "100% DPI uses the designed fixed client size");
    expect(
        yoga::fixed_window_client_size(120).width == 600
            && yoga::fixed_window_client_size(120).height == 518,
        "125% DPI scales the fixed client size");
    expect(
        yoga::fixed_window_client_size(144).width == 720
            && yoga::fixed_window_client_size(144).height == 621,
        "150% DPI scales the fixed client size");
    expect(
        yoga::fixed_window_client_size(192).width == 960
            && yoga::fixed_window_client_size(192).height == 828,
        "200% DPI scales the fixed client size");

    expect(
        yoga::validate_supported_charge_values(40, 5).valid,
        "40/5 public preset is supported");
    expect(
        yoga::validate_supported_charge_values(60, 5).valid,
        "60/5 public preset is supported");
    expect(
        yoga::validate_supported_charge_values(80, 5).valid,
        "80/5 public preset is supported");
    expect(
        yoga::validate_supported_charge_values(100, 5).valid,
        "100/5 public preset is supported");
    expect(
        !yoga::validate_supported_charge_values(90, 5).valid,
        "custom public ceiling is rejected");
    expect(
        !yoga::validate_supported_charge_values(80, 6).valid,
        "non-5 public hysteresis is rejected");
    expect(yoga::is_experimental(40, 5), "40/5 is physically unverified");
    expect(yoga::is_experimental(60, 5), "60/5 is physically unverified");
    expect(!yoga::is_experimental(80, 5), "80/5 is source baseline");
    expect(!yoga::is_experimental(100, 5), "100/5 is source baseline");
    const auto request = yoga::make_charge_request(80, 5);
    expect(
        sizeof(yoga::SystemPowerStatusLayout) == 12,
        "SYSTEM_POWER_STATUS layout is 12 bytes");
    expect(
        sizeof(yoga::SystemBatteryStateLayout) == 32,
        "SYSTEM_BATTERY_STATE layout is 32 bytes");
    expect(sizeof(request) == 12, "request structure is 12 bytes");
    expect(request.enabled == 1, "request enables charge control");
    expect(request.target_ceiling == 80, "request includes ceiling");
    expect(request.restart_delta == 5, "request includes fixed restart delta");
    bool unsupported_request_rejected = false;
    try {
        static_cast<void>(yoga::make_charge_request(80, 7));
    } catch (const std::invalid_argument&) {
        unsupported_request_rejected = true;
    }
    expect(
        unsupported_request_rejected,
        "writer request builder rejects unsupported hysteresis");
}

void test_parsing() {
    expect(yoga::parse_positive_decimal(L"0") == 0, "zero parses");
    expect(yoga::parse_positive_decimal(L"100") == 100, "decimal parses");
    expect(!yoga::parse_positive_decimal(L""), "empty input fails");
    expect(!yoga::parse_positive_decimal(L"-1"), "negative input fails");
    expect(!yoga::parse_positive_decimal(L"8x"), "non-numeric fails");
    expect(
        !yoga::parse_positive_decimal(L"999999999999999"),
        "overflow fails");

}

void test_telemetry_unknowns() {
    yoga::RawTelemetry raw;
    raw.ac_line_status = std::uint8_t{255};
    raw.battery_life_percent = std::uint8_t{255};
    raw.battery_present = true;
    raw.rate_milliwatts = std::numeric_limits<std::int32_t>::min();
    raw.remaining_milliwatt_hours =
        std::numeric_limits<std::uint32_t>::max();
    raw.estimated_seconds =
        std::numeric_limits<std::uint32_t>::max();

    const auto unknown = yoga::normalize_telemetry(raw);
    expect(!unknown.adapter_connected, "unknown AC remains unavailable");
    expect(!unknown.percentage, "unknown percent remains unavailable");
    expect(!unknown.watts, "unknown watts remain unavailable");
    expect(!unknown.remaining_wh, "unknown energy remains unavailable");
    expect(!unknown.runtime_seconds, "unknown runtime remains unavailable");
    expect(
        unknown.state == yoga::BatteryState::unavailable,
        "unknown state remains unavailable");

    yoga::RawTelemetry partial;
    partial.ac_line_status = std::uint8_t{1};
    partial.battery_life_percent = std::uint8_t{67};
    const auto partial_status = yoga::normalize_telemetry(partial);
    expect(
        partial_status.percentage == 67
            && partial_status.adapter_connected == true,
        "valid system status survives battery-state failure");
    expect(
        partial_status.state == yoga::BatteryState::unavailable,
        "battery-state fields remain unavailable");

    yoga::RawTelemetry live;
    live.ac_line_status = std::uint8_t{0};
    live.battery_life_percent = std::uint8_t{42};
    live.battery_present = true;
    live.charging = false;
    live.discharging = true;
    live.rate_milliwatts = -12345;
    live.remaining_milliwatt_hours = 23456;
    live.estimated_seconds = 3600;
    const auto telemetry = yoga::normalize_telemetry(live);
    expect(
        telemetry.watts && *telemetry.watts == -12.345,
        "signed discharging power is preserved");
    expect(
        telemetry.remaining_wh && *telemetry.remaining_wh == 23.456,
        "remaining energy converts to Wh");
    expect(
        telemetry.runtime_seconds == 3600U,
        "valid runtime is preserved");
    expect(
        telemetry.state == yoga::BatteryState::discharging,
        "discharge state is derived");
}

void test_compatibility() {
    auto registry = supported_registry();
    FakeHasher hasher;
    expect(
        yoga::check_compatibility(
            registry, hasher, L"C:\\Windows").compatible,
        "exact supported configuration is accepted");
    expect(
        hasher.last_path.ends_with(
            L"qcpmicglink8380.inf_arm64_201a62abd5050d1f\\"
            L"qcpmicglink8380.sys"),
        "driver path resolves below Windows root");

    const int calls_before_empty_root = hasher.calls;
    expect(
        !yoga::check_compatibility(registry, hasher, L"").compatible,
        "empty Windows root is rejected");
    expect(
        hasher.calls == calls_before_empty_root,
        "driver hashing does not run with an unresolved Windows root");

    auto wrong_model = supported_registry();
    wrong_model.values[
        L"HARDWARE\\DESCRIPTION\\System\\BIOS|SystemProductName"] = L"OTHER";
    expect(
        !yoga::check_compatibility(
            wrong_model, hasher, L"C:\\Windows").compatible,
        "wrong model is rejected");

    auto wrong_bios = supported_registry();
    wrong_bios.values[
        L"HARDWARE\\DESCRIPTION\\System\\BIOS|BIOSVersion"] = L"OTHER";
    expect(
        !yoga::check_compatibility(
            wrong_bios, hasher, L"C:\\Windows").compatible,
        "wrong BIOS is rejected");

    auto wrong_path = supported_registry();
    wrong_path.values[
        L"SYSTEM\\CurrentControlSet\\Services\\qcpmicglink|ImagePath"] =
        L"\\Other";
    expect(
        !yoga::check_compatibility(
            wrong_path, hasher, L"C:\\Windows").compatible,
        "wrong driver path is rejected");

    hasher.hash = L"00000000";
    expect(
        !yoga::check_compatibility(
            registry, hasher, L"C:\\Windows").compatible,
        "wrong driver hash is rejected");
}

}  // namespace

int main() {
    test_validation_and_request();
    test_parsing();
    test_telemetry_unknowns();
    test_compatibility();
    if (failures != 0) {
        return 1;
    }
    std::cout << "All core tests passed.\n";
    return 0;
}
