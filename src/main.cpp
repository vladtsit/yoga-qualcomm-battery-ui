#include "windows_services.h"
#include "yoga_core.h"

#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <format>
#include <unordered_map>
#include <string>
#include <string_view>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")

namespace {

constexpr UINT_PTR kRefreshTimer = 1;
constexpr UINT kRefreshIntervalMs = 5000;
constexpr wchar_t kWindowClass[] = L"YogaBatteryControl.MainWindow";
constexpr wchar_t kSingleInstanceMutex[] =
    L"Local\\YogaBatteryControl.SingleInstance";
constexpr DWORD kMainWindowStyle =
    WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;

constexpr int kIdLimitSlider = 1001;
constexpr int kIdSetLimit = 1002;
constexpr int kIdRefresh = 1003;
constexpr int kIdOpenLog = 1004;
constexpr int kIdAbout = 1005;

void set_control_text(HWND control, const std::wstring_view text) {
    if (control == nullptr) {
        return;
    }
    std::wstring desired(text);
    const int current_length = GetWindowTextLengthW(control);
    std::wstring current(static_cast<std::size_t>(current_length) + 1, L'\0');
    GetWindowTextW(control, current.data(), current_length + 1);
    current.resize(static_cast<std::size_t>(current_length));
    if (current == desired) {
        return;
    }
    SetWindowTextW(control, desired.c_str());
    InvalidateRect(control, nullptr, TRUE);
    UpdateWindow(control);
}

bool system_uses_dark_mode() {
    DWORD value = 1;
    DWORD length = sizeof(value);
    if (RegGetValueW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"AppsUseLightTheme",
            RRF_RT_REG_DWORD,
            nullptr,
            &value,
            &length) == ERROR_SUCCESS) {
        return value == 0;
    }
    return false;
}

std::wstring state_text(const yoga::BatteryState state) {
    switch (state) {
    case yoga::BatteryState::not_present:
        return L"Not present";
    case yoga::BatteryState::charging:
        return L"Charging";
    case yoga::BatteryState::discharging:
        return L"Discharging";
    case yoga::BatteryState::idle:
        return L"Idle";
    case yoga::BatteryState::charging_and_discharging:
        return L"Charging and discharging";
    case yoga::BatteryState::unavailable:
        return L"Unavailable";
    }
    return L"Unavailable";
}

std::wstring runtime_text(const std::optional<std::uint32_t> seconds) {
    if (!seconds) {
        return L"Unavailable";
    }
    return std::format(
        L"{:d} h {:02d} min",
        *seconds / 3600,
        (*seconds % 3600) / 60);
}

std::wstring decimal_text(const std::optional<double> value) {
    return value
        ? yoga::format_decimal_one_place(*value)
        : L"Unavailable";
}

class MainWindow {
public:
    explicit MainWindow(HINSTANCE instance)
        : instance_(instance) {
    }

    ~MainWindow() {
        if (font_ != nullptr) {
            DeleteObject(font_);
        }
        if (large_font_ != nullptr) {
            DeleteObject(large_font_);
        }
        if (background_brush_ != nullptr) {
            DeleteObject(background_brush_);
        }
        if (card_brush_ != nullptr) {
            DeleteObject(card_brush_);
        }
    }

    bool initialize() {
        WNDCLASSEXW window_class{
            .cbSize = sizeof(window_class),
            .style = CS_HREDRAW | CS_VREDRAW,
            .lpfnWndProc = window_proc_entry,
            .hInstance = instance_,
            .hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(1)),
            .hCursor = LoadCursorW(nullptr, IDC_ARROW),
            .hbrBackground = nullptr,
            .lpszClassName = kWindowClass,
            .hIconSm = LoadIconW(instance_, MAKEINTRESOURCEW(1)),
        };
        if (RegisterClassExW(&window_class) == 0) {
            return false;
        }

        const UINT dpi = GetDpiForSystem();
        desired_outer_size_ = outer_size_for_dpi(dpi);
        POINT origin{};
        const HMONITOR monitor =
            MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO monitor_info{.cbSize = sizeof(monitor_info)};
        GetMonitorInfoW(monitor, &monitor_info);
        const int left = monitor_info.rcWork.left
            + std::max(
                0L,
                (monitor_info.rcWork.right
                    - monitor_info.rcWork.left
                    - desired_outer_size_.cx) / 2);
        const int top = monitor_info.rcWork.top
            + std::max(
                0L,
                (monitor_info.rcWork.bottom
                    - monitor_info.rcWork.top
                    - desired_outer_size_.cy) / 2);

        window_ = CreateWindowExW(
            WS_EX_APPWINDOW,
            kWindowClass,
            L"Yoga Battery Control",
            kMainWindowStyle,
            left,
            top,
            desired_outer_size_.cx,
            desired_outer_size_.cy,
            nullptr,
            nullptr,
            instance_,
            this);
        if (window_ == nullptr) {
            return false;
        }

        if (!yoga::is_process_elevated()) {
            MessageBoxW(
                window_,
                L"The standalone application must run as administrator. "
                L"No unelevated fallback is available.",
                L"Elevation required",
                MB_OK | MB_ICONERROR);
            return false;
        }

        log(
            settings_store_.clear_legacy_startup_entry()
                ? L"legacy.startup.cleaned"
                : L"legacy.startup.cleanup_failed",
            L"per-user Run entry");
        settings_ = settings_store_.load();
        pending_limit_ = settings_.last_ceiling.value_or(80);
        set_slider_to_pending();
        refresh();
        log(
            L"app.started",
            std::format(
                L"mode=standalone elevated=true compatibility={} "
                L"reason={}",
                compatibility_.compatible ? L"pass" : L"fail",
                compatibility_.reason));
        return true;
    }

    int run() {
        ShowWindow(window_, SW_SHOWNORMAL);
        UpdateWindow(window_);
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            if (IsDialogMessageW(window_, &message)) {
                continue;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        return static_cast<int>(message.wParam);
    }

private:
    static LRESULT CALLBACK window_proc_entry(
        HWND window,
        UINT message,
        WPARAM wparam,
        LPARAM lparam) {
        MainWindow* app = nullptr;
        if (message == WM_NCCREATE) {
            const auto create =
                reinterpret_cast<CREATESTRUCTW*>(lparam);
            app = static_cast<MainWindow*>(create->lpCreateParams);
            SetWindowLongPtrW(
                window,
                GWLP_USERDATA,
                reinterpret_cast<LONG_PTR>(app));
            app->window_ = window;
        } else {
            app = reinterpret_cast<MainWindow*>(
                GetWindowLongPtrW(window, GWLP_USERDATA));
        }
        return app != nullptr
            ? app->window_proc(window, message, wparam, lparam)
            : DefWindowProcW(window, message, wparam, lparam);
    }

    LRESULT window_proc(
        HWND window,
        const UINT message,
        const WPARAM wparam,
        const LPARAM lparam) {
        switch (message) {
        case WM_CREATE:
            RegisterPowerSettingNotification(
                window, &GUID_ACDC_POWER_SOURCE, DEVICE_NOTIFY_WINDOW_HANDLE);
            RegisterPowerSettingNotification(
                window,
                &GUID_BATTERY_PERCENTAGE_REMAINING,
                DEVICE_NOTIFY_WINDOW_HANDLE);
            create_controls();
            SetTimer(window, kRefreshTimer, kRefreshIntervalMs, nullptr);
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wparam)) {
            case kIdSetLimit:
                return handle_set_limit();
            case kIdRefresh:
                refresh();
                return 0;
            case kIdOpenLog:
                open_log();
                return 0;
            case kIdAbout:
                show_about();
                return 0;
            default:
                break;
            }
            break;
        case WM_HSCROLL:
            if (reinterpret_cast<HWND>(lparam) == limit_slider_) {
                update_pending_from_slider();
                return 0;
            }
            break;
        case WM_TIMER:
            if (wparam == kRefreshTimer) {
                refresh();
            }
            return 0;
        case WM_POWERBROADCAST:
            refresh();
            return TRUE;
        case WM_DPICHANGED: {
            const auto* suggested =
                reinterpret_cast<const RECT*>(lparam);
            const UINT dpi = HIWORD(wparam);
            desired_outer_size_ = outer_size_for_dpi(dpi);
            SetWindowPos(
                window,
                nullptr,
                suggested->left,
                suggested->top,
                desired_outer_size_.cx,
                desired_outer_size_.cy,
                SWP_NOZORDER | SWP_NOACTIVATE);
            create_controls();
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
            info->ptMinTrackSize.x = desired_outer_size_.cx;
            info->ptMinTrackSize.y = desired_outer_size_.cy;
            info->ptMaxTrackSize = info->ptMinTrackSize;
            return 0;
        }
        case WM_THEMECHANGED:
        case WM_SETTINGCHANGE:
            dark_mode_ = system_uses_dark_mode();
            apply_theme();
            InvalidateRect(window, nullptr, TRUE);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(window, &paint);
            RECT bounds{};
            GetClientRect(window, &bounds);
            FillRect(dc, &bounds, background_brush());

            const UINT dpi = GetDpiForWindow(window);
            auto scale = [dpi](int value) {
                return MulDiv(value, dpi, 96);
            };
            HBRUSH card = card_brush();
            HPEN border = CreatePen(
                PS_SOLID,
                1,
                dark_mode_ ? RGB(70, 70, 70) : RGB(220, 220, 220));
            const HGDIOBJ previous_brush = SelectObject(dc, card);
            const HGDIOBJ previous_pen = SelectObject(dc, border);
            RoundRect(
                dc,
                scale(12),
                scale(38),
                scale(468),
                scale(136),
                scale(14),
                scale(14));
            RoundRect(
                dc,
                scale(12),
                scale(150),
                scale(468),
                scale(386),
                scale(14),
                scale(14));
            SelectObject(dc, previous_brush);
            SelectObject(dc, previous_pen);
            DeleteObject(border);
            EndPaint(window, &paint);
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            const HWND control =
                reinterpret_cast<HWND>(lparam);
            const auto surface = control_surface_.find(control);
            const bool in_card = surface != control_surface_.end()
                && surface->second == yoga::ControlSurface::card;
            const COLORREF background =
                in_card ? card_color() : background_color();
            SetTextColor(
                reinterpret_cast<HDC>(wparam),
                dark_mode_ ? RGB(235, 235, 235) : RGB(30, 30, 30));
            SetBkMode(reinterpret_cast<HDC>(wparam), OPAQUE);
            SetBkColor(reinterpret_cast<HDC>(wparam), background);
            return reinterpret_cast<LRESULT>(
                in_card ? card_brush() : background_brush());
        }
        case WM_CTLCOLORDLG:
            SetBkColor(
                reinterpret_cast<HDC>(wparam), background_color());
            return reinterpret_cast<LRESULT>(background_brush());
        case WM_ERASEBKGND: {
            RECT bounds{};
            GetClientRect(window, &bounds);
            FillRect(
                reinterpret_cast<HDC>(wparam),
                &bounds,
                background_brush());
            return TRUE;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            break;
        }
        return DefWindowProcW(window, message, wparam, lparam);
    }

    COLORREF background_color() const {
        return dark_mode_ ? RGB(32, 32, 32) : RGB(248, 248, 248);
    }

    COLORREF card_color() const {
        return dark_mode_ ? RGB(42, 42, 42) : RGB(255, 255, 255);
    }

    static SIZE outer_size_for_dpi(const UINT dpi) {
        const auto client = yoga::fixed_window_client_size(dpi);
        RECT bounds{0, 0, client.width, client.height};
        AdjustWindowRectExForDpi(
            &bounds,
            kMainWindowStyle,
            FALSE,
            WS_EX_APPWINDOW,
            dpi);
        return {
            bounds.right - bounds.left,
            bounds.bottom - bounds.top};
    }

    HBRUSH background_brush() {
        if (background_brush_ == nullptr
            || background_color() != brush_color_) {
            if (background_brush_ != nullptr) {
                DeleteObject(background_brush_);
            }
            brush_color_ = background_color();
            background_brush_ = CreateSolidBrush(brush_color_);
        }
        return background_brush_;
    }

    HBRUSH card_brush() {
        if (card_brush_ == nullptr
            || card_color() != card_brush_color_) {
            if (card_brush_ != nullptr) {
                DeleteObject(card_brush_);
            }
            card_brush_color_ = card_color();
            card_brush_ = CreateSolidBrush(card_brush_color_);
        }
        return card_brush_;
    }

    void create_controls() {
        while (HWND child = GetTopWindow(window_)) {
            DestroyWindow(child);
        }
        if (font_ != nullptr) {
            DeleteObject(font_);
            font_ = nullptr;
        }
        if (large_font_ != nullptr) {
            DeleteObject(large_font_);
            large_font_ = nullptr;
        }
        control_surface_.clear();

        const UINT dpi = GetDpiForWindow(window_);
        auto scale = [dpi](int value) {
            return MulDiv(value, dpi, 96);
        };
        font_ = CreateFontW(
            -scale(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        large_font_ = CreateFontW(
            -scale(28), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

        auto make_static = [&](
            int y,
            int height,
            const wchar_t* text,
            bool multiline = false,
            HFONT font = nullptr) {
            HWND control = CreateWindowExW(
                0,
                L"STATIC",
                text,
                WS_CHILD | WS_VISIBLE | SS_LEFT
                    | (multiline ? SS_EDITCONTROL : 0),
                scale(24),
                scale(y),
                scale(432),
                scale(height),
                window_,
                nullptr,
                instance_,
                nullptr);
            SendMessageW(
                control,
                WM_SETFONT,
                reinterpret_cast<WPARAM>(
                    font != nullptr ? font : font_),
                TRUE);
            control_surface_[control] =
                yoga::control_surface_for_y(y);
            return control;
        };
        auto make_button = [&](
            int x,
            int y,
            int width,
            int id,
            const wchar_t* text) {
            HWND control = CreateWindowExW(
                0,
                L"BUTTON",
                text,
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                scale(x),
                scale(y),
                scale(width),
                scale(36),
                window_,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                instance_,
                nullptr);
            SendMessageW(
                control, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
            return control;
        };

        admin_line_ = make_static(
            12,
            24,
            L"Yoga Battery Control • Administrator");
        telemetry_line_ =
            make_static(
                46,
                38,
                L"Reading battery status...",
                false,
                large_font_);
        metrics_line_ =
            make_static(86, 24, L"AC: Unavailable");
        compatibility_line_ =
            make_static(116, 24, L"Checking support...");
        make_static(156, 22, L"Charge limit");
        limit_line_ =
            make_static(178, 40, L"Not requested", false, large_font_);
        pending_line_ =
            make_static(220, 22, L"No limit request recorded");
        limit_note_ = make_static(
            244,
            22,
            L"Last successful request — no firmware readback.");
        limit_slider_ = CreateWindowExW(
            0,
            TRACKBAR_CLASSW,
            nullptr,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP
                | TBS_AUTOTICKS | TBS_TOOLTIPS,
            scale(24),
            scale(276),
            scale(432),
            scale(34),
            window_,
            reinterpret_cast<HMENU>(
                static_cast<INT_PTR>(kIdLimitSlider)),
            instance_,
            nullptr);
        SendMessageW(limit_slider_, TBM_SETRANGE, TRUE, MAKELONG(0, 3));
        SendMessageW(limit_slider_, TBM_SETTICFREQ, 1, 0);
        SendMessageW(limit_slider_, TBM_SETPAGESIZE, 0, 1);
        SendMessageW(limit_slider_, TBM_SETLINESIZE, 0, 1);
        auto make_slider_label = [&](
            int x,
            const wchar_t* text) {
            HWND label = CreateWindowExW(
                0,
                L"STATIC",
                text,
                WS_CHILD | WS_VISIBLE | SS_CENTER,
                scale(x),
                scale(312),
                scale(40),
                scale(20),
                window_,
                nullptr,
                instance_,
                nullptr);
            SendMessageW(
                label, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
            control_surface_[label] = yoga::ControlSurface::card;
        };
        make_slider_label(14, L"40%");
        make_slider_label(142, L"60%");
        make_slider_label(270, L"80%");
        make_slider_label(398, L"100%");
        set_limit_button_ =
            make_button(24, 344, 150, kIdSetLimit, L"Set limit");
        refresh_button_ =
            make_button(184, 344, 82, kIdRefresh, L"Refresh");
        open_log_button_ =
            make_button(276, 344, 88, kIdOpenLog, L"Open log");
        about_button_ =
            make_button(374, 344, 66, kIdAbout, L"About");

        set_slider_to_pending();
        apply_theme();
        update_controls();
    }

    void apply_theme() {
        BOOL dark = dark_mode_;
        DwmSetWindowAttribute(
            window_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        const auto theme =
            dark_mode_ ? L"DarkMode_Explorer" : L"Explorer";
        for (HWND control : {
                 limit_slider_,
                 set_limit_button_,
                 refresh_button_,
                 open_log_button_,
                 about_button_}) {
            SetWindowTheme(control, theme, nullptr);
        }
        if (background_brush_ != nullptr) {
            DeleteObject(background_brush_);
            background_brush_ = nullptr;
        }
        if (card_brush_ != nullptr) {
            DeleteObject(card_brush_);
            card_brush_ = nullptr;
        }
        RedrawWindow(
            window_,
            nullptr,
            nullptr,
            RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
        InvalidateRect(window_, nullptr, TRUE);
    }

    void refresh_compatibility() {
        yoga::WindowsRegistryReader registry;
        yoga::WindowsFileHasher hasher;
        compatibility_ = yoga::check_compatibility(
            registry, hasher, yoga::windows_directory());
    }

    void refresh() {
        telemetry_ = telemetry_provider_.read();
        refresh_compatibility();
        update_controls();
    }

    void update_controls() {
        if (window_ == nullptr || telemetry_line_ == nullptr) {
            return;
        }
        set_control_text(
            telemetry_line_,
            telemetry_.percentage
                ? std::format(
                    L"{}%  •  {}",
                    *telemetry_.percentage,
                    state_text(telemetry_.state))
                : std::format(
                    L"Percentage unavailable  •  {}",
                    state_text(telemetry_.state)));
        std::wstring metrics =
            telemetry_.adapter_connected
                ? (*telemetry_.adapter_connected
                    ? L"AC connected"
                    : L"On battery")
                : L"AC unavailable";
        if (telemetry_.watts) {
            metrics += L"  •  " + decimal_text(telemetry_.watts) + L" W";
        }
        if (telemetry_.remaining_wh) {
            metrics +=
                L"  •  " + decimal_text(telemetry_.remaining_wh) + L" Wh";
        }
        if (telemetry_.runtime_seconds) {
            metrics +=
                L"  •  " + runtime_text(telemetry_.runtime_seconds);
        }
        set_control_text(metrics_line_, metrics);
        set_control_text(
            compatibility_line_,
            compatibility_.compatible
                ? L"Ready"
                : L"Not supported");
        set_control_text(
            limit_line_,
            settings_.last_ceiling
                ? std::format(L"{}%", *settings_.last_ceiling)
                : L"Not requested");

        const bool enabled = compatibility_.compatible && !writing_;
        EnableWindow(limit_slider_, enabled);
        EnableWindow(set_limit_button_, enabled);
        update_pending_display();
        InvalidateRect(window_, nullptr, FALSE);
    }

    void set_slider_to_pending() {
        const auto index =
            yoga::supported_preset_index(pending_limit_).value_or(2);
        SendMessageW(
            limit_slider_,
            TBM_SETPOS,
            TRUE,
            static_cast<LPARAM>(index));
    }

    void update_pending_from_slider() {
        const auto position = static_cast<std::size_t>(
            SendMessageW(limit_slider_, TBM_GETPOS, 0, 0));
        pending_limit_ =
            yoga::supported_preset_ceiling(position).value_or(80);
        request_failed_ = false;
        update_pending_display();
    }

    void update_pending_display() {
        set_control_text(
            pending_line_,
            yoga::charge_limit_status(
                settings_.last_ceiling,
                pending_limit_,
                writing_,
                request_failed_));
    }

    void restore_pending_to_remembered() {
        pending_limit_ = settings_.last_ceiling.value_or(80);
        set_slider_to_pending();
        update_pending_display();
    }

    void restore_after_failed_request() {
        request_failed_ = true;
        restore_pending_to_remembered();
        update_controls();
        repaint_window();
    }

    void repaint_window() {
        RedrawWindow(
            window_,
            nullptr,
            nullptr,
            RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    }

    LRESULT handle_set_limit() {
        if (writing_) {
            log(L"ui.set_limit.ignored", L"write already active");
            return 0;
        }
        update_pending_from_slider();
        const auto preset =
            yoga::supported_preset_values(pending_limit_);
        if (!preset) {
            log(L"ui.set_limit.invalid", std::format(
                L"limit={}", pending_limit_));
            restore_pending_to_remembered();
            return 0;
        }
        log(
            L"ui.set_limit",
            std::format(
                L"limit={} hysteresis={}",
                preset->ceiling,
                preset->hysteresis));
        update_pending_display();
        write_preset(preset->ceiling, preset->hysteresis);
        return 0;
    }

    void write_preset(const int ceiling, const int hysteresis) {
        const auto validation =
            yoga::validate_supported_charge_values(ceiling, hysteresis);
        if (!validation.valid) {
            log(L"write.validation.failed", validation.message);
            MessageBoxW(
                window_,
                validation.message.c_str(),
                L"Invalid preset",
                MB_OK | MB_ICONWARNING);
            restore_after_failed_request();
            return;
        }
        if (!yoga::is_process_elevated()) {
            log(L"write.elevation.failed", L"token is not elevated");
            MessageBoxW(
                window_,
                L"The process is no longer elevated. No charge request was "
                L"sent. Restart the application and approve UAC.",
                L"Elevation required",
                MB_OK | MB_ICONERROR);
            restore_after_failed_request();
            return;
        }

        refresh();
        log(
            compatibility_.compatible
                ? L"write.compatibility.passed"
                : L"write.compatibility.failed",
            compatibility_.reason);
        if (!compatibility_.compatible) {
            MessageBoxW(
                window_,
                L"Preset writing is disabled because the strict hardware, "
                L"BIOS, driver path, or driver hash check failed. No request "
                L"was sent. See Open log for diagnostics.",
                L"Compatibility check failed",
                MB_OK | MB_ICONWARNING);
            restore_after_failed_request();
            return;
        }

        if (yoga::is_experimental(ceiling, hysteresis)
            && MessageBoxW(
                window_,
                L"This 40% or 60% preset still requires physical firmware "
                L"behavior validation. The source utility baseline is 80/100 "
                L"with a 5-point hysteresis.\n\nContinue with this preset?",
                L"Physical validation required",
                MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
            log(L"write.experimental.cancelled", L"user declined");
            restore_after_failed_request();
            return;
        }

        refresh_compatibility();
        log(
            compatibility_.compatible
                ? L"write.compatibility.final_passed"
                : L"write.compatibility.final_failed",
            compatibility_.reason);
        if (!compatibility_.compatible) {
            update_controls();
            restore_after_failed_request();
            MessageBoxW(
                window_,
                L"Compatibility changed before the write. No charge request "
                L"was sent, and the remembered position was restored.",
                L"Compatibility changed",
                MB_OK | MB_ICONWARNING);
            return;
        }

        writing_ = true;
        request_failed_ = false;
        update_controls();
        repaint_window();
        try {
            const auto request =
                yoga::make_charge_request(ceiling, hysteresis);
            log(
                L"driver.request.validated",
                std::format(
                    L"size={} limit={} hysteresis={}",
                    sizeof(request),
                    ceiling,
                    hysteresis));
            yoga::WindowsDeviceWriter writer(
                [&](const std::wstring_view stage,
                    const std::wstring_view detail) {
                    log(stage, detail);
                });
            writer.write_charge_request(request);
        } catch (const std::exception& error) {
            std::string narrow(error.what());
            log(
                L"driver.write.failed",
                std::wstring(narrow.begin(), narrow.end()));
            writing_ = false;
            restore_after_failed_request();
            MessageBoxW(
                window_,
                std::format(
                    L"The charge request failed. No remembered limit was "
                    L"updated.\n\n{}\n\nSee Open log for diagnostics.",
                    std::wstring(narrow.begin(), narrow.end())).c_str(),
                L"Charge request failed",
                MB_OK | MB_ICONERROR);
            return;
        }

        log(
            L"driver.write.completed",
            std::format(L"limit={} hysteresis={}", ceiling, hysteresis));
        auto updated_settings = settings_;
        updated_settings.last_ceiling = ceiling;
        updated_settings.last_hysteresis = hysteresis;
        if (!settings_store_.save(updated_settings)) {
            log(
                L"last_request.save_failed",
                L"request succeeded; remembered value was not updated");
            writing_ = false;
            restore_after_failed_request();
            MessageBoxW(
                window_,
                L"The driver completed the request, but the last-successful "
                L"value could not be persisted. The prior remembered value "
                L"remains unchanged; no firmware readback is available.",
                L"Setting not persisted",
                MB_OK | MB_ICONWARNING);
            return;
        } else {
            settings_ = updated_settings;
            pending_limit_ = ceiling;
            request_failed_ = false;
            log(
                L"last_request.saved",
                std::format(L"limit={} hysteresis={}", ceiling, hysteresis));
        }

        writing_ = false;
        update_controls();
        repaint_window();
        MessageBoxW(
            window_,
            std::format(
                L"Requested {}% with a 5-point restart delta.\n\n"
                L"This is the last successful request, not firmware "
                L"readback.",
                ceiling).c_str(),
            L"Charge request sent",
            MB_OK | MB_ICONINFORMATION);
    }

    bool log(
        const std::wstring_view stage,
        const std::wstring_view detail,
        const bool notify = false) {
        if (diagnostic_log_.write(stage, detail)) {
            return true;
        }
        if (notify && !log_failure_reported_) {
            log_failure_reported_ = true;
            MessageBoxW(
                window_,
                std::format(
                    L"Diagnostics could not be written (Win32 {}). "
                    L"The action can continue, but diagnostics will be "
                    L"unavailable.\n\nExpected log path:\n{}",
                    diagnostic_log_.last_error(),
                    diagnostic_log_.path()).c_str(),
                L"Diagnostic log unavailable",
                MB_OK | MB_ICONWARNING);
        }
        return false;
    }

    void open_log() {
        if (!log(L"ui.open_log", L"Open log requested", true)) {
            return;
        }
        const auto path = diagnostic_log_.path();
        const auto result = reinterpret_cast<INT_PTR>(
            ShellExecuteW(
                window_, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        if (result <= 32) {
            log(
                L"log.open_failed",
                std::format(L"ShellExecute={}", result));
            MessageBoxW(
                window_,
                std::format(
                    L"The diagnostic log could not be opened.\n\n{}",
                    path).c_str(),
                L"Open log failed",
                MB_OK | MB_ICONERROR);
        }
    }

    void show_about() {
        log(L"ui.about_opened", L"About requested", true);
        MessageBoxW(
            window_,
            std::format(
                L"Yoga Battery Control\n\n"
                L"Standalone elevated application. UAC is requested once at "
                L"startup; writes then happen directly in this process. "
                L"40/60/80/100 are fixed presets with hysteresis 5.\n\n"
                L"Compatibility:\n{}\n"
                L"40/5 and 60/5 still require physical firmware validation.\n\n"
                L"The displayed charge limit is the last successful request, "
                L"not firmware readback.\n\n"
                L"Diagnostic log:\n{}",
                compatibility_.reason,
                diagnostic_log_.path()).c_str(),
            L"About Yoga Battery Control",
            MB_OK | MB_ICONINFORMATION);
    }

    HINSTANCE instance_;
    HWND window_ = nullptr;
    HWND admin_line_ = nullptr;
    HWND telemetry_line_ = nullptr;
    HWND metrics_line_ = nullptr;
    HWND compatibility_line_ = nullptr;
    HWND limit_line_ = nullptr;
    HWND limit_note_ = nullptr;
    HWND pending_line_ = nullptr;
    HWND limit_slider_ = nullptr;
    HWND set_limit_button_ = nullptr;
    HWND refresh_button_ = nullptr;
    HWND open_log_button_ = nullptr;
    HWND about_button_ = nullptr;
    HFONT font_ = nullptr;
    HFONT large_font_ = nullptr;
    HBRUSH background_brush_ = nullptr;
    HBRUSH card_brush_ = nullptr;
    SIZE desired_outer_size_{};
    COLORREF brush_color_ = RGB(0, 0, 0);
    COLORREF card_brush_color_ = RGB(0, 0, 0);
    std::unordered_map<HWND, yoga::ControlSurface> control_surface_;
    bool dark_mode_ = system_uses_dark_mode();
    bool log_failure_reported_ = false;
    bool writing_ = false;
    bool request_failed_ = false;
    int pending_limit_ = 80;
    yoga::WindowsTelemetryProvider telemetry_provider_;
    yoga::UserSettingsStore settings_store_;
    yoga::WindowsDiagnosticLog diagnostic_log_;
    yoga::UserSettings settings_;
    yoga::Telemetry telemetry_;
    yoga::CompatibilityDecision compatibility_;
};

}  // namespace

int WINAPI wWinMain(
    HINSTANCE instance,
    HINSTANCE,
    PWSTR command_line,
    int) {
    INITCOMMONCONTROLSEX common_controls{
        .dwSize = sizeof(common_controls),
        .dwICC = ICC_WIN95_CLASSES,
    };
    InitCommonControlsEx(&common_controls);

    if (command_line != nullptr && *command_line != L'\0') {
        MessageBoxW(
            nullptr,
            L"This standalone application does not accept command-line "
            L"options. No hidden writer mode or file input is supported.",
            L"Yoga Battery Control",
            MB_OK | MB_ICONERROR);
        return 1;
    }
    if (!yoga::is_process_elevated()) {
        MessageBoxW(
            nullptr,
            L"Yoga Battery Control must be approved through the Windows UAC prompt. "
            L"An unelevated fallback is intentionally unavailable.",
            L"Elevation required",
            MB_OK | MB_ICONERROR);
        return 1;
    }

    HANDLE instance_mutex =
        CreateMutexW(nullptr, TRUE, kSingleInstanceMutex);
    if (instance_mutex == nullptr) {
        return 1;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(instance_mutex);
        return 0;
    }

    MainWindow app(instance);
    if (!app.initialize()) {
        CloseHandle(instance_mutex);
        return 1;
    }
    const int result = app.run();
    CloseHandle(instance_mutex);
    return result;
}
