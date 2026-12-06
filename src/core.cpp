#include "yoga_core.h"

#include <algorithm>
#include <cwctype>
#include <format>
#include <iterator>
#include <limits>
#include <stdexcept>

namespace yoga {
namespace {

constexpr std::wstring_view kBiosKey =
    L"HARDWARE\\DESCRIPTION\\System\\BIOS";
constexpr std::wstring_view kServiceKey =
    L"SYSTEM\\CurrentControlSet\\Services\\qcpmicglink";

std::wstring uppercase(std::wstring_view text) {
    std::wstring result(text);
    for (wchar_t& character : result) {
        character = static_cast<wchar_t>(std::towupper(character));
    }
    return result;
}

bool starts_with(std::wstring_view text, std::wstring_view prefix) {
    return text.size() >= prefix.size()
        && text.substr(0, prefix.size()) == prefix;
}

}  // namespace

ValidationResult validate_supported_charge_values(
    const int ceiling,
    const int hysteresis) {
    const auto preset = supported_preset_values(ceiling);
    if (!preset || hysteresis != preset->hysteresis) {
        return {
            false,
            L"Supported charge presets are 40%, 60%, 80%, and 100% "
            L"with a fixed 5-point hysteresis."};
    }
    return {true, L""};
}

bool is_experimental(const int ceiling, const int hysteresis) {
    return (ceiling != 80 && ceiling != 100) || hysteresis != 5;
}

bool is_accepted_registry_string_kind(const std::uint32_t kind) {
    return kind == kRegistryStringType
        || kind == kRegistryExpandStringType;
}

std::optional<PresetValues> supported_preset_values(
    const int ceiling) {
    if (!supported_preset_index(ceiling)) {
        return std::nullopt;
    }
    return PresetValues{ceiling, 5};
}

std::optional<std::size_t> supported_preset_index(const int ceiling) {
    const auto found = std::find(
        kSupportedChargeCeilings.begin(),
        kSupportedChargeCeilings.end(),
        ceiling);
    if (found == kSupportedChargeCeilings.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(
        std::distance(kSupportedChargeCeilings.begin(), found));
}

std::optional<int> supported_preset_ceiling(const std::size_t index) {
    if (index >= kSupportedChargeCeilings.size()) {
        return std::nullopt;
    }
    return kSupportedChargeCeilings[index];
}

std::optional<int> parse_positive_decimal(std::wstring_view text) {
    if (text.empty()) {
        return std::nullopt;
    }

    int value = 0;
    for (const wchar_t character : text) {
        if (character < L'0' || character > L'9') {
            return std::nullopt;
        }
        const int digit = character - L'0';
        if (value > (std::numeric_limits<int>::max() - digit) / 10) {
            return std::nullopt;
        }
        value = value * 10 + digit;
    }
    return value;
}

std::wstring format_decimal_one_place(const double value) {
    return std::format(L"{:.1f}", value);
}

std::wstring charge_limit_status(
    const std::optional<int> remembered,
    const int pending,
    const bool writing,
    const bool request_failed,
    const bool persistence_failed,
    const bool has_pending_selection) {
    if (writing) {
        return std::format(L"Setting {}%…", pending);
    }
    if (persistence_failed && remembered) {
        return std::format(
            L"Requested {}% this session — settings could not be saved",
            *remembered);
    }
    if (!remembered) {
        return has_pending_selection
            ? std::format(
                L"Selected: {}% — press Set limit", pending)
            : L"No limit request recorded";
    }
    if (request_failed) {
        return L"Last successful request unchanged";
    }
    if (pending != *remembered || has_pending_selection) {
        return std::format(
            L"Pending: {}% — press Set limit", pending);
    }
    return std::format(
        L"Last successful request • no firmware readback");
}

ControlSurface control_surface_for_y(const int top_dip) {
    return ((top_dip >= kTelemetryCardTop
                && top_dip <= kTelemetryCardBottom)
            || (top_dip >= kChargeCardTop
                && top_dip <= kChargeCardBottom))
        ? ControlSurface::card
        : ControlSurface::window;
}

WindowClientSize fixed_window_client_size(const unsigned int dpi) {
    const auto scale = [dpi](const unsigned int value) {
        return static_cast<int>((value * dpi + 48) / 96);
    };
    return {
        scale(kFixedWindowLogicalWidth),
        scale(kFixedWindowLogicalHeight)};
}

RefreshPlan refresh_plan(
    const bool explicit_refresh,
    const bool write) {
    return {
        .telemetry = explicit_refresh || !write,
        .compatibility = explicit_refresh || write,
    };
}

ChargeRequest make_charge_request(const int ceiling, const int hysteresis) {
    if (!validate_supported_charge_values(ceiling, hysteresis).valid) {
        throw std::invalid_argument("Invalid charge request.");
    }
    return {
        1,
        static_cast<std::int32_t>(ceiling),
        static_cast<std::int32_t>(hysteresis)};
}

Telemetry normalize_telemetry(const RawTelemetry& raw) {
    Telemetry result;

    if (raw.ac_line_status == 0) {
        result.adapter_connected = false;
    } else if (raw.ac_line_status == 1) {
        result.adapter_connected = true;
    } else if (raw.ac_on_line) {
        result.adapter_connected = *raw.ac_on_line;
    }
    if (raw.battery_life_percent
        && *raw.battery_life_percent <= 100) {
        result.percentage = static_cast<int>(*raw.battery_life_percent);
    }

    if (!raw.battery_present) {
        return result;
    }
    if (!*raw.battery_present) {
        result.state = BatteryState::not_present;
        return result;
    }

    const bool charging = raw.charging.value_or(false);
    const bool discharging = raw.discharging.value_or(false);
    if (charging && discharging) {
        result.state = BatteryState::charging_and_discharging;
    } else if (charging) {
        result.state = BatteryState::charging;
    } else if (discharging) {
        result.state = BatteryState::discharging;
    } else if (raw.charging && raw.discharging) {
        result.state = BatteryState::idle;
    }

    if (raw.rate_milliwatts
        && *raw.rate_milliwatts != std::numeric_limits<std::int32_t>::min()) {
        result.watts = static_cast<double>(*raw.rate_milliwatts) / 1000.0;
    }
    if (raw.remaining_milliwatt_hours
        && *raw.remaining_milliwatt_hours
            != std::numeric_limits<std::uint32_t>::max()) {
        result.remaining_wh =
            static_cast<double>(*raw.remaining_milliwatt_hours) / 1000.0;
    }
    if (raw.estimated_seconds
        && *raw.estimated_seconds != std::numeric_limits<std::uint32_t>::max()
        && *raw.estimated_seconds > 0
        && result.adapter_connected == false
        && discharging) {
        result.runtime_seconds = *raw.estimated_seconds;
    }

    return result;
}

CompatibilityDecision check_compatibility(
    IRegistryReader& registry,
    IFileHasher& hasher,
    const std::wstring_view windows_root) {
    const auto manufacturer =
        registry.read_machine_string(kBiosKey, L"SystemManufacturer");
    const auto model =
        registry.read_machine_string(kBiosKey, L"SystemProductName");
    const auto bios =
        registry.read_machine_string(kBiosKey, L"BIOSVersion");

    if (!manufacturer
        || uppercase(*manufacturer) != kExpectedManufacturer
        || !model
        || !starts_with(*model, kExpectedModelPrefix)
        || !bios
        || *bios != kExpectedBios) {
        return {false, L"Requires Lenovo 83ED with BIOS NHCN62WW."};
    }

    const auto image =
        registry.read_machine_string(kServiceKey, L"ImagePath");
    if (!image || *image != kExpectedDriverImage) {
        return {false, L"Installed qcpmicglink driver path does not match."};
    }

    constexpr std::wstring_view kSystemRootPrefix = L"\\SystemRoot\\";
    if (windows_root.empty()) {
        return {false, L"Could not resolve the Windows directory."};
    }
    std::wstring driver_path(windows_root);
    if (!driver_path.empty() && driver_path.back() != L'\\') {
        driver_path.push_back(L'\\');
    }
    driver_path.append(
        kExpectedDriverImage.substr(kSystemRootPrefix.size()));

    const auto actual_hash = hasher.sha256_file(driver_path);
    if (!actual_hash) {
        return {
            false,
            L"Could not inspect the installed qcpmicglink driver."};
    }
    if (uppercase(*actual_hash) != kExpectedDriverSha256) {
        return {
            false,
            L"Installed qcpmicglink driver SHA-256 does not match."};
    }

    return {
        true,
        L"Supported Lenovo 83ED hardware and exact driver."};
}

}  // namespace yoga
