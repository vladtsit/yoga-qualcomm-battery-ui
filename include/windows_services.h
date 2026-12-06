#pragma once

#include "yoga_core.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace yoga {

class WindowsRegistryReader final : public IRegistryReader {
public:
    std::optional<std::wstring> read_machine_string(
        std::wstring_view key,
        std::wstring_view value) override;
};

class WindowsFileHasher final : public IFileHasher {
public:
    std::optional<std::wstring> sha256_file(
        std::wstring_view path) override;
};

class WindowsTelemetryProvider final : public ITelemetryProvider {
public:
    Telemetry read() override;
};

class WindowsDeviceWriter final : public IDeviceWriter {
public:
    using StageCallback =
        std::function<void(std::wstring_view, std::wstring_view)>;

    explicit WindowsDeviceWriter(StageCallback callback = {});
    void write_charge_request(const ChargeRequest& request) override;

private:
    StageCallback stage_callback_;
};

std::wstring windows_directory();
bool is_process_elevated();

class WindowsDiagnosticLog {
public:
    WindowsDiagnosticLog();

    bool write(std::wstring_view stage, std::wstring_view detail);
    std::wstring path() const;
    unsigned long last_error() const;

private:
    bool ensure_directory();
    bool rotate_if_needed();

    std::wstring directory_;
    std::wstring path_;
    std::wstring old_path_;
    unsigned long last_error_ = 0;
};

struct UserSettings {
    bool start_with_windows = false;
    std::optional<int> last_ceiling;
    std::optional<int> last_hysteresis;
};

class UserSettingsStore {
public:
    UserSettings load();
    bool save(const UserSettings& settings);
    bool set_start_with_windows(bool enabled);

private:
    static constexpr std::wstring_view kSettingsKey =
        L"Software\\YogaBatteryTray";
    static constexpr std::wstring_view kRunKey =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    static constexpr std::wstring_view kRunName = L"YogaBatteryTray";
};

}  // namespace yoga
