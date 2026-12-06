#include "windows_services.h"

#include <windows.h>
#include <bcrypt.h>
#include <powrprof.h>
#include <securitybaseapi.h>
#include <knownfolders.h>
#include <shlobj_core.h>

#include <array>
#include <algorithm>
#include <filesystem>
#include <format>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

#pragma comment(lib, "advapi32.lib")

namespace yoga {
namespace {

class ScopedHandle {
public:
    explicit ScopedHandle(HANDLE handle = INVALID_HANDLE_VALUE)
        : handle_(handle) {
    }

    ~ScopedHandle() {
        if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
    }

    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    HANDLE get() const {
        return handle_;
    }

private:
    HANDLE handle_;
};

std::wstring read_registry_string(
    HKEY root,
    const std::wstring_view key,
    const std::wstring_view value) {
    HKEY opened = nullptr;
    if (RegOpenKeyExW(
            root,
            std::wstring(key).c_str(),
            0,
            KEY_READ | KEY_WOW64_64KEY,
            &opened) != ERROR_SUCCESS) {
        return {};
    }

    DWORD type = 0;
    DWORD bytes = 0;
    const std::wstring value_name(value);
    LONG result = RegQueryValueExW(
        opened,
        value_name.c_str(),
        nullptr,
        &type,
        nullptr,
        &bytes);
    std::wstring text;
    if (result == ERROR_SUCCESS
        && is_accepted_registry_string_kind(static_cast<std::uint32_t>(type))
        && bytes >= sizeof(wchar_t)) {
        text.resize(bytes / sizeof(wchar_t));
        result = RegQueryValueExW(
            opened,
            value_name.c_str(),
            nullptr,
            nullptr,
            reinterpret_cast<BYTE*>(text.data()),
            &bytes);
        if (result == ERROR_SUCCESS) {
            while (!text.empty() && text.back() == L'\0') {
                text.pop_back();
            }
        } else {
            text.clear();
        }
    }
    RegCloseKey(opened);
    return text;
}

}  // namespace

std::optional<std::wstring> WindowsRegistryReader::read_machine_string(
    const std::wstring_view key,
    const std::wstring_view value) {
    auto text = read_registry_string(HKEY_LOCAL_MACHINE, key, value);
    if (text.empty()) {
        return std::nullopt;
    }
    return text;
}

std::optional<std::wstring> WindowsFileHasher::sha256_file(
    const std::wstring_view path) {
    ScopedHandle file(CreateFileW(
        std::wstring(path).c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (file.get() == INVALID_HANDLE_VALUE) {
        return std::nullopt;
    }

    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    DWORD object_size = 0;
    DWORD length = 0;
    if (BCryptOpenAlgorithmProvider(
            &algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0
        || BCryptGetProperty(
            algorithm,
            BCRYPT_OBJECT_LENGTH,
            reinterpret_cast<PUCHAR>(&object_size),
            sizeof(object_size),
            &length,
            0) < 0) {
        if (algorithm != nullptr) {
            BCryptCloseAlgorithmProvider(algorithm, 0);
        }
        return std::nullopt;
    }

    std::vector<UCHAR> object(object_size);
    if (BCryptCreateHash(
            algorithm,
            &hash,
            object.data(),
            object_size,
            nullptr,
            0,
            0) < 0) {
        BCryptCloseAlgorithmProvider(algorithm, 0);
        return std::nullopt;
    }

    std::array<UCHAR, 64 * 1024> buffer{};
    bool successful = true;
    DWORD read = 0;
    do {
        if (!ReadFile(
                file.get(),
                buffer.data(),
                static_cast<DWORD>(buffer.size()),
                &read,
                nullptr)) {
            successful = false;
            break;
        }
        if (read != 0
            && BCryptHashData(hash, buffer.data(), read, 0) < 0) {
            successful = false;
            break;
        }
    } while (read != 0);

    DWORD digest_size = 0;
    std::vector<UCHAR> digest;
    if (successful
        && BCryptGetProperty(
            hash,
            BCRYPT_HASH_LENGTH,
            reinterpret_cast<PUCHAR>(&digest_size),
            sizeof(digest_size),
            &length,
            0) >= 0) {
        digest.resize(digest_size);
        if (BCryptFinishHash(hash, digest.data(), digest_size, 0) < 0) {
            successful = false;
        }
    } else {
        successful = false;
    }

    BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!successful) {
        return std::nullopt;
    }

    std::wstring result;
    for (const UCHAR byte : digest) {
        result += std::format(L"{:02X}", byte);
    }
    return result;
}

Telemetry WindowsTelemetryProvider::read() {
    SYSTEM_POWER_STATUS power_status{};
    SYSTEM_BATTERY_STATE battery_state{};
    if (!GetSystemPowerStatus(&power_status)) {
        return {};
    }
    constexpr ULONG kSystemBatteryStateLevel = 5;
    const NTSTATUS power_result = CallNtPowerInformation(
        static_cast<POWER_INFORMATION_LEVEL>(kSystemBatteryStateLevel),
        nullptr,
        0,
        &battery_state,
        static_cast<ULONG>(sizeof(battery_state)));
    if (power_result != 0) {
        return normalize_telemetry({
            .ac_line_status = power_status.ACLineStatus,
            .battery_life_percent = power_status.BatteryLifePercent,
            .battery_present = std::nullopt});
    }

    return normalize_telemetry({
        .ac_line_status = power_status.ACLineStatus,
        .battery_life_percent = power_status.BatteryLifePercent,
        .ac_on_line = battery_state.AcOnLine != 0,
        .battery_present = battery_state.BatteryPresent != 0,
        .charging = battery_state.Charging != 0,
        .discharging = battery_state.Discharging != 0,
        .rate_milliwatts = battery_state.Rate,
        .remaining_milliwatt_hours = battery_state.RemainingCapacity,
        .estimated_seconds = battery_state.EstimatedTime,
    });
}

WindowsDeviceWriter::WindowsDeviceWriter(StageCallback callback)
    : stage_callback_(std::move(callback)) {
}

void WindowsDeviceWriter::write_charge_request(
    const ChargeRequest& request) {
    if (request.enabled != 1
        || !validate_supported_charge_values(
            request.target_ceiling, request.restart_delta).valid) {
        throw std::invalid_argument("Invalid device request.");
    }

    ScopedHandle device(CreateFileW(
        std::wstring(kDevicePath).c_str(),
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (device.get() == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (stage_callback_) {
            stage_callback_(
                L"driver.open.failed",
                std::format(L"Win32={}", error));
        }
        throw std::runtime_error(
            "Unable to open the Qualcomm battery manager (Win32 "
            + std::to_string(error) + ").");
    }
    if (stage_callback_) {
        stage_callback_(L"driver.open.success", L"no command sent");
    }

    DWORD bytes_returned = 0;
    if (!DeviceIoControl(
            device.get(),
            kDeviceIoControlCode,
            const_cast<ChargeRequest*>(&request),
            static_cast<DWORD>(sizeof(request)),
            nullptr,
            0,
            &bytes_returned,
            nullptr)) {
        const DWORD error = GetLastError();
        if (stage_callback_) {
            stage_callback_(
                L"driver.write.failed",
                std::format(L"Win32={}", error));
        }
        throw std::runtime_error(
            "The charge-limit request failed (Win32 "
            + std::to_string(error) + ").");
    }
    if (stage_callback_) {
        stage_callback_(
            L"driver.write.success",
            std::format(
                L"ceiling={} hysteresis={}",
                request.target_ceiling,
                request.restart_delta));
    }
}

std::wstring windows_directory() {
    std::array<wchar_t, 32768> path{};
    const UINT length =
        GetWindowsDirectoryW(path.data(), static_cast<UINT>(path.size()));
    if (length == 0 || length >= path.size()) {
        return {};
    }
    return std::wstring(path.data(), length);
}

bool is_process_elevated() {
    HANDLE token_handle = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token_handle)) {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD length = 0;
    const bool result = GetTokenInformation(
        token_handle,
        TokenElevation,
        &elevation,
        sizeof(elevation),
        &length)
        && elevation.TokenIsElevated != 0;
    CloseHandle(token_handle);
    return result;
}

WindowsDiagnosticLog::WindowsDiagnosticLog() {
    PWSTR local_app_data = nullptr;
    const HRESULT result = SHGetKnownFolderPath(
        FOLDERID_LocalAppData,
        KF_FLAG_CREATE,
        nullptr,
        &local_app_data);
    if (FAILED(result) || local_app_data == nullptr) {
        path_ =
            L"%LOCALAPPDATA%\\YogaBatteryControl\\YogaBatteryControl.log";
        last_error_ = static_cast<unsigned long>(HRESULT_CODE(result));
        if (local_app_data != nullptr) {
            CoTaskMemFree(local_app_data);
        }
        return;
    }

    directory_ = std::wstring(local_app_data) + L"\\YogaBatteryControl";
    CoTaskMemFree(local_app_data);
    path_ = directory_ + L"\\YogaBatteryControl.log";
    old_path_ = path_ + L".old";
}

bool WindowsDiagnosticLog::ensure_directory() {
    if (directory_.empty()) {
        if (last_error_ == 0) {
            last_error_ = ERROR_DIRECTORY;
        }
        return false;
    }
    if (CreateDirectoryW(directory_.c_str(), nullptr)
        || GetLastError() == ERROR_ALREADY_EXISTS) {
        last_error_ = 0;
        return true;
    }
    last_error_ = GetLastError();
    return false;
}

bool WindowsDiagnosticLog::rotate_if_needed() {
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if (!GetFileAttributesExW(
            path_.c_str(), GetFileExInfoStandard, &attributes)) {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            return true;
        }
        last_error_ = error;
        return false;
    }

    ULARGE_INTEGER size{
        .LowPart = attributes.nFileSizeLow,
        .HighPart = attributes.nFileSizeHigh,
    };
    if (!should_rotate_diagnostic_log(
            size.QuadPart, kMaxDiagnosticLogBytes)) {
        return true;
    }
    if (!MoveFileExW(
            path_.c_str(),
            old_path_.c_str(),
            MOVEFILE_REPLACE_EXISTING)) {
        last_error_ = GetLastError();
        return false;
    }
    return true;
}

bool WindowsDiagnosticLog::write(
    const std::wstring_view stage,
    const std::wstring_view detail) {
    if (!ensure_directory() || !rotate_if_needed()) {
        return false;
    }

    SYSTEMTIME time{};
    GetLocalTime(&time);
    auto safe_stage = std::wstring(stage);
    auto safe_detail = std::wstring(detail);
    for (std::wstring* field : {&safe_stage, &safe_detail}) {
        std::replace(field->begin(), field->end(), L'\r', L' ');
        std::replace(field->begin(), field->end(), L'\n', L' ');
    }
    const auto line = std::format(
        L"{:04d}-{:02d}-{:02d}T{:02d}:{:02d}:{:02d}.{:03d} [{}] {}\r\n",
        static_cast<int>(time.wYear),
        static_cast<int>(time.wMonth),
        static_cast<int>(time.wDay),
        static_cast<int>(time.wHour),
        static_cast<int>(time.wMinute),
        static_cast<int>(time.wSecond),
        static_cast<int>(time.wMilliseconds),
        safe_stage,
        safe_detail);
    const int byte_count = WideCharToMultiByte(
        CP_UTF8,
        WC_ERR_INVALID_CHARS,
        line.c_str(),
        static_cast<int>(line.size()),
        nullptr,
        0,
        nullptr,
        nullptr);
    if (byte_count <= 0) {
        last_error_ = GetLastError();
        return false;
    }
    std::vector<char> bytes(static_cast<std::size_t>(byte_count));
    if (WideCharToMultiByte(
            CP_UTF8,
            WC_ERR_INVALID_CHARS,
            line.c_str(),
            static_cast<int>(line.size()),
            bytes.data(),
            static_cast<int>(bytes.size()),
            nullptr,
            nullptr) != static_cast<int>(bytes.size())) {
        last_error_ = GetLastError();
        return false;
    }

    ScopedHandle file(CreateFileW(
        path_.c_str(),
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (file.get() == INVALID_HANDLE_VALUE) {
        last_error_ = GetLastError();
        return false;
    }
    DWORD written = 0;
    const bool write_succeeded = WriteFile(
            file.get(),
            bytes.data(),
            static_cast<DWORD>(bytes.size()),
            &written,
            nullptr);
    if (!write_succeeded || written != bytes.size()) {
        last_error_ = write_succeeded ? ERROR_WRITE_FAULT : GetLastError();
        return false;
    }
    last_error_ = 0;
    return true;
}

std::wstring WindowsDiagnosticLog::path() const {
    return path_;
}

unsigned long WindowsDiagnosticLog::last_error() const {
    return last_error_;
}

UserSettings UserSettingsStore::load() {
    auto read_key = [](const std::wstring_view key_path) {
        UserSettings settings;
        HKEY key = nullptr;
        if (RegOpenKeyExW(
                HKEY_CURRENT_USER,
                key_path.data(),
                0,
                KEY_READ,
                &key) != ERROR_SUCCESS) {
            return settings;
        }

        auto read_dword = [&](const wchar_t* name) {
            DWORD type = 0;
            DWORD value = 0;
            DWORD bytes = sizeof(value);
            if (RegQueryValueExW(
                    key,
                    name,
                    nullptr,
                    &type,
                    reinterpret_cast<BYTE*>(&value),
                    &bytes) == ERROR_SUCCESS
                && type == REG_DWORD) {
                return std::optional<int>(static_cast<int>(value));
            }
            return std::optional<int>{};
        };
        settings.last_ceiling = read_dword(L"LastCeiling");
        settings.last_hysteresis = read_dword(L"LastHysteresis");
        RegCloseKey(key);

        if (!settings.last_ceiling
            || !settings.last_hysteresis
            || !validate_supported_charge_values(
                *settings.last_ceiling,
                *settings.last_hysteresis).valid) {
            settings.last_ceiling.reset();
            settings.last_hysteresis.reset();
        }
        return settings;
    };

    auto settings = read_key(kSettingsKey);
    if (settings.last_ceiling) {
        RegDeleteKeyW(HKEY_CURRENT_USER, kLegacySettingsKey.data());
        return settings;
    }

    settings = read_key(kLegacySettingsKey);
    if (settings.last_ceiling && save(settings)) {
        RegDeleteKeyW(HKEY_CURRENT_USER, kLegacySettingsKey.data());
        return settings;
    }
    if (!settings.last_ceiling) {
        RegDeleteKeyW(HKEY_CURRENT_USER, kLegacySettingsKey.data());
    }
    return settings;
}

bool UserSettingsStore::save(const UserSettings& settings) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(
            HKEY_CURRENT_USER,
            kSettingsKey.data(),
            0,
            nullptr,
            REG_OPTION_NON_VOLATILE,
            KEY_WRITE,
            nullptr,
            &key,
            nullptr) != ERROR_SUCCESS) {
        return false;
    }

    bool success = true;
    auto write_dword = [&](const wchar_t* name, const int value) {
        const DWORD raw = static_cast<DWORD>(value);
        return RegSetValueExW(
            key,
            name,
            0,
            REG_DWORD,
            reinterpret_cast<const BYTE*>(&raw),
            sizeof(raw)) == ERROR_SUCCESS;
    };
    if (settings.last_ceiling && settings.last_hysteresis) {
        success = write_dword(L"LastCeiling", *settings.last_ceiling)
            && write_dword(L"LastHysteresis", *settings.last_hysteresis);
    }
    RegCloseKey(key);
    return success;
}

bool UserSettingsStore::clear_legacy_startup_entry() {
    constexpr std::wstring_view kRunKey =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    constexpr std::wstring_view kRunName = L"YogaBatteryTray";
    HKEY key = nullptr;
    const LSTATUS open_result = RegOpenKeyExW(
            HKEY_CURRENT_USER,
            kRunKey.data(),
            0,
            KEY_SET_VALUE,
            &key);
    if (open_result != ERROR_SUCCESS) {
        return open_result == ERROR_FILE_NOT_FOUND
            || open_result == ERROR_PATH_NOT_FOUND;
    }
    const LSTATUS result = RegDeleteValueW(key, kRunName.data());
    RegCloseKey(key);
    return result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND;
}

}  // namespace yoga
