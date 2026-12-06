#include "windows_services.h"
#include "yoga_core.h"

#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")

namespace {

constexpr UINT kTrayMessage = WM_APP + 1;
constexpr UINT kExplorerRestartedMessageMinimum = 0x0400;
constexpr UINT_PTR kRefreshTimer = 1;
constexpr UINT_PTR kWriterTimer = 2;
constexpr UINT kRefreshIntervalMs = 5000;
constexpr UINT kWriterPollIntervalMs = 250;
constexpr UINT kNotifyIconId = 1;
constexpr wchar_t kWindowClass[] = L"YogaBatteryTray.HiddenWindow";
constexpr wchar_t kPopupClass[] = L"YogaBatteryTray.Popup";
constexpr wchar_t kSingleInstanceMutex[] =
    L"Local\\YogaBatteryTray.SingleInstance";

constexpr int kIdPreset80 = 1001;
constexpr int kIdPreset100 = 1002;
constexpr int kIdCeiling = 1003;
constexpr int kIdHysteresis = 1004;
constexpr int kIdApply = 1005;

constexpr int kMenuOpen = 2001;
constexpr int kMenuRefresh = 2002;
constexpr int kMenuStartup = 2003;
constexpr int kMenuAbout = 2004;
constexpr int kMenuExit = 2005;

std::wstring trim(std::wstring text) {
    const auto first = text.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(L" \t\r\n");
    return text.substr(first, last - first + 1);
}

std::vector<std::wstring> application_arguments() {
    int count = 0;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> raw(
        CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    std::vector<std::wstring> result;
    for (int index = 1; raw && index < count; ++index) {
        result.emplace_back(raw.get()[index]);
    }
    return result;
}

std::wstring text_from_control(HWND control) {
    const int length = GetWindowTextLengthW(control);
    std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
    GetWindowTextW(control, text.data(), length + 1);
    text.resize(static_cast<std::size_t>(std::max(0, length)));
    return text;
}

void set_control_text(HWND control, const std::wstring_view text) {
    SetWindowTextW(control, std::wstring(text).c_str());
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
    const std::uint32_t hours = *seconds / 3600;
    const std::uint32_t minutes = (*seconds % 3600) / 60;
    return std::format(L"{:d} h {:02d} min", hours, minutes);
}

std::wstring decimal_text(const std::optional<double> value) {
    if (!value) {
        return L"Unavailable";
    }
    return std::format(L"{:+.1f}", *value);
}

class TrayApplication {
public:
    explicit TrayApplication(HINSTANCE instance)
        : instance_(instance) {
    }

    ~TrayApplication() {
        if (font_ != nullptr) {
            DeleteObject(font_);
        }
        remove_icon();
    }

    bool initialize() {
        explorer_restart_message_ =
            RegisterWindowMessageW(L"TaskbarCreated");
        WNDCLASSEXW window_class{
            .cbSize = sizeof(window_class),
            .lpfnWndProc = window_proc_entry,
            .hInstance = instance_,
            .hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(1)),
            .lpszClassName = kWindowClass,
            .hIconSm = LoadIconW(instance_, MAKEINTRESOURCEW(1)),
        };
        if (RegisterClassExW(&window_class) == 0) {
            return false;
        }

        WNDCLASSEXW popup_class{
            .cbSize = sizeof(popup_class),
            .style = CS_HREDRAW | CS_VREDRAW,
            .lpfnWndProc = popup_proc_entry,
            .hInstance = instance_,
            .hCursor = LoadCursorW(nullptr, IDC_ARROW),
            .hbrBackground = nullptr,
            .lpszClassName = kPopupClass,
        };
        if (RegisterClassExW(&popup_class) == 0) {
            return false;
        }

        window_ = CreateWindowExW(
            0,
            kWindowClass,
            L"Yoga Battery Tray",
            WS_OVERLAPPED,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            0,
            0,
            nullptr,
            nullptr,
            instance_,
            this);
        if (window_ == nullptr) {
            return false;
        }

        settings_ = settings_store_.load();
        refresh();
        return add_icon();
    }

    int run() {
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            if (popup_ != nullptr
                && IsDialogMessageW(popup_, &message)) {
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
        TrayApplication* app = nullptr;
        if (message == WM_NCCREATE) {
            const auto create =
                reinterpret_cast<CREATESTRUCTW*>(lparam);
            app = static_cast<TrayApplication*>(create->lpCreateParams);
            SetWindowLongPtrW(
                window,
                GWLP_USERDATA,
                reinterpret_cast<LONG_PTR>(app));
            app->window_ = window;
        } else {
            app = reinterpret_cast<TrayApplication*>(
                GetWindowLongPtrW(window, GWLP_USERDATA));
        }
        if (app != nullptr) {
            return app->window_proc(window, message, wparam, lparam);
        }
        return DefWindowProcW(window, message, wparam, lparam);
    }

    static LRESULT CALLBACK popup_proc_entry(
        HWND window,
        UINT message,
        WPARAM wparam,
        LPARAM lparam) {
        TrayApplication* app = nullptr;
        if (message == WM_NCCREATE) {
            const auto create =
                reinterpret_cast<CREATESTRUCTW*>(lparam);
            app = static_cast<TrayApplication*>(create->lpCreateParams);
            SetWindowLongPtrW(
                window,
                GWLP_USERDATA,
                reinterpret_cast<LONG_PTR>(app));
            app->popup_ = window;
        } else {
            app = reinterpret_cast<TrayApplication*>(
                GetWindowLongPtrW(window, GWLP_USERDATA));
        }
        if (app != nullptr) {
            return app->popup_proc(window, message, wparam, lparam);
        }
        return DefWindowProcW(window, message, wparam, lparam);
    }

    LRESULT window_proc(
        HWND window,
        const UINT message,
        const WPARAM wparam,
        const LPARAM lparam) {
        if (message == explorer_restart_message_
            && explorer_restart_message_
                >= kExplorerRestartedMessageMinimum) {
            add_icon();
            return 0;
        }
        switch (message) {
        case WM_CREATE:
            RegisterPowerSettingNotification(
                window,
                &GUID_ACDC_POWER_SOURCE,
                DEVICE_NOTIFY_WINDOW_HANDLE);
            RegisterPowerSettingNotification(
                window,
                &GUID_BATTERY_PERCENTAGE_REMAINING,
                DEVICE_NOTIFY_WINDOW_HANDLE);
            return 0;
        case kTrayMessage:
            if (LOWORD(lparam) == WM_LBUTTONUP) {
                toggle_popup();
            } else if (LOWORD(lparam) == WM_RBUTTONUP
                || LOWORD(lparam) == WM_CONTEXTMENU) {
                show_menu();
            }
            return 0;
        case WM_POWERBROADCAST:
            refresh();
            return TRUE;
        case WM_TIMER:
            if (wparam == kWriterTimer) {
                finish_writer_if_complete();
            } else if (wparam == kRefreshTimer && IsWindowVisible(popup_)) {
                refresh();
            }
            return 0;
        case WM_DESTROY:
            remove_icon();
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window, message, wparam, lparam);
        }
    }

    LRESULT popup_proc(
        HWND window,
        const UINT message,
        const WPARAM wparam,
        const LPARAM lparam) {
        switch (message) {
        case WM_CREATE:
            create_popup_controls();
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wparam)) {
            case kIdPreset80:
                set_control_text(ceiling_edit_, L"80");
                set_control_text(hysteresis_edit_, L"5");
                update_apply_state();
                return 0;
            case kIdPreset100:
                set_control_text(ceiling_edit_, L"100");
                set_control_text(hysteresis_edit_, L"5");
                update_apply_state();
                return 0;
            case kIdApply:
                apply_values();
                return 0;
            case kIdCeiling:
            case kIdHysteresis:
                if (HIWORD(wparam) == EN_CHANGE) {
                    update_apply_state();
                }
                return 0;
            default:
                break;
            }
            break;
        case WM_PAINT:
            paint_popup();
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wparam) == WA_INACTIVE) {
                hide_popup();
            }
            return 0;
        case WM_KEYDOWN:
            if (wparam == VK_ESCAPE) {
                hide_popup();
                return 0;
            }
            break;
        case WM_DPICHANGED: {
            const auto* suggested = reinterpret_cast<const RECT*>(lparam);
            if (suggested != nullptr) {
                SetWindowPos(
                    window,
                    nullptr,
                    suggested->left,
                    suggested->top,
                    suggested->right - suggested->left,
                    suggested->bottom - suggested->top,
                    SWP_NOZORDER | SWP_NOACTIVATE);
            }
            rebuild_popup_controls();
            return 0;
        }
        case WM_CLOSE:
            hide_popup();
            return 0;
        case WM_DESTROY:
            popup_ = nullptr;
            return 0;
        case WM_CTLCOLORSTATIC:
            SetTextColor(
                reinterpret_cast<HDC>(wparam),
                dark_mode_ ? RGB(232, 232, 232) : RGB(32, 32, 32));
            SetBkMode(reinterpret_cast<HDC>(wparam), TRANSPARENT);
            return reinterpret_cast<LRESULT>(GetStockObject(NULL_BRUSH));
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED:
            dark_mode_ = system_uses_dark_mode();
            apply_theme();
            InvalidateRect(window, nullptr, TRUE);
            return 0;
        default:
            break;
        }
        return DefWindowProcW(window, message, wparam, lparam);
    }

    bool add_icon() {
        NOTIFYICONDATAW data{};
        data.cbSize = sizeof(data);
        data.hWnd = window_;
        data.uID = kNotifyIconId;
        data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        data.uCallbackMessage = kTrayMessage;
        data.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(1));
        update_tooltip(data);
        Shell_NotifyIconW(NIM_DELETE, &data);
        return Shell_NotifyIconW(NIM_ADD, &data) != FALSE;
    }

    void update_icon() {
        if (window_ == nullptr) {
            return;
        }
        NOTIFYICONDATAW data{};
        data.cbSize = sizeof(data);
        data.hWnd = window_;
        data.uID = kNotifyIconId;
        data.uFlags = NIF_TIP;
        update_tooltip(data);
        Shell_NotifyIconW(NIM_MODIFY, &data);
    }

    void update_tooltip(NOTIFYICONDATAW& data) {
        std::wstring tooltip =
            telemetry_.percentage
                ? std::format(L"Yoga Battery - {}%", *telemetry_.percentage)
                : L"Yoga Battery - percentage unavailable";
        const std::size_t length =
            std::min(
                tooltip.size(),
                static_cast<std::size_t>(ARRAYSIZE(data.szTip) - 1));
        std::copy_n(tooltip.begin(), length, data.szTip);
        data.szTip[length] = L'\0';
    }

    void remove_icon() {
        if (window_ == nullptr) {
            return;
        }
        NOTIFYICONDATAW data{};
        data.cbSize = sizeof(data);
        data.hWnd = window_;
        data.uID = kNotifyIconId;
        Shell_NotifyIconW(NIM_DELETE, &data);
    }

    void refresh() {
        telemetry_ = telemetry_provider_.read();
        auto registry = std::make_unique<yoga::WindowsRegistryReader>();
        yoga::WindowsFileHasher hasher;
        compatibility_ = yoga::check_compatibility(
            *registry, hasher, yoga::windows_directory());
        settings_ = settings_store_.load();
        update_icon();
        update_popup();
    }

    void toggle_popup() {
        if (popup_ != nullptr && IsWindowVisible(popup_)) {
            hide_popup();
            return;
        }
        if (popup_ == nullptr) {
            create_popup();
        }
        if (popup_ == nullptr) {
            return;
        }
        refresh();
        position_popup();
        ShowWindow(popup_, SW_SHOW);
        SetForegroundWindow(popup_);
        SetTimer(window_, kRefreshTimer, kRefreshIntervalMs, nullptr);
    }

    void hide_popup() {
        if (popup_ != nullptr) {
            ShowWindow(popup_, SW_HIDE);
            KillTimer(window_, kRefreshTimer);
        }
    }

    void create_popup() {
        const UINT dpi = GetDpiForSystem();
        const int width = MulDiv(390, dpi, 96);
        const int height = MulDiv(510, dpi, 96);
        popup_ = CreateWindowExW(
            WS_EX_TOOLWINDOW,
            kPopupClass,
            L"Yoga Battery",
            WS_POPUP,
            0,
            0,
            width,
            height,
            window_,
            nullptr,
            instance_,
            this);
    }

    void create_popup_controls() {
        const UINT dpi = GetDpiForWindow(popup_);
        auto scale = [dpi](int value) { return MulDiv(value, dpi, 96); };
        font_ = CreateFontW(
            -scale(14),
            0,
            0,
            0,
            FW_NORMAL,
            FALSE,
            FALSE,
            FALSE,
            DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE,
            L"Segoe UI");

        auto make_static = [&](int y, const wchar_t* text, int id = 0) {
            HWND control = CreateWindowExW(
                0,
                L"STATIC",
                text,
                WS_CHILD | WS_VISIBLE | SS_LEFT,
                scale(20),
                scale(y),
                scale(350),
                scale(24),
                popup_,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                instance_,
                nullptr);
            SendMessageW(
                control, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
            return control;
        };
        title_ = make_static(17, L"Yoga Battery");
        telemetry_line_ = make_static(60, L"Reading battery status...");
        adapter_line_ = make_static(88, L"Adapter: Unavailable");
        power_line_ = make_static(116, L"Battery power: Unavailable");
        energy_line_ = make_static(144, L"Remaining: Unavailable");
        runtime_line_ = make_static(172, L"Runtime: Unavailable");
        compatibility_line_ =
            make_static(212, L"Checking compatibility...");
        last_request_line_ =
            make_static(278, L"Last requested: Not recorded");
        HWND selection_hint = make_static(
            306,
            L"Presets select values. Apply writes and requests one UAC prompt.");
        SetWindowPos(
            selection_hint,
            nullptr,
            scale(20),
            scale(306),
            scale(350),
            scale(24),
            SWP_NOZORDER);
        warning_line_ =
            make_static(334, L"Apply requests one UAC prompt for the hardware write.");

        auto make_button = [&](int x, int y, int width, int id, const wchar_t* text) {
            HWND control = CreateWindowExW(
                0,
                L"BUTTON",
                text,
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                scale(x),
                scale(y),
                scale(width),
                scale(34),
                popup_,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                instance_,
                nullptr);
            SendMessageW(
                control, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
            return control;
        };
        make_button(20, 370, 105, kIdPreset80, L"Select 80%");
        make_button(135, 370, 105, kIdPreset100, L"Select 100%");
        HWND ceiling_label = make_static(417, L"Custom charge ceiling");
        SetWindowPos(
            ceiling_label,
            nullptr,
            scale(20),
            scale(417),
            scale(120),
            scale(22),
            SWP_NOZORDER);
        ceiling_edit_ = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            L"EDIT",
            settings_.last_ceiling
                ? std::to_wstring(*settings_.last_ceiling).c_str()
                : L"80",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER,
            scale(20),
            scale(442),
            scale(100),
            scale(30),
            popup_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdCeiling)),
            instance_,
            nullptr);
        HWND hysteresis_label = make_static(417, L"Hysteresis");
        SetWindowPos(
            hysteresis_label,
            nullptr,
            scale(150),
            scale(417),
            scale(100),
            scale(22),
            SWP_NOZORDER);
        hysteresis_edit_ = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            L"EDIT",
            settings_.last_hysteresis
                ? std::to_wstring(*settings_.last_hysteresis).c_str()
                : L"5",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER,
            scale(150),
            scale(442),
            scale(100),
            scale(30),
            popup_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdHysteresis)),
            instance_,
            nullptr);
        apply_button_ = make_button(270, 438, 100, kIdApply, L"Apply");

        for (HWND control : {ceiling_edit_, hysteresis_edit_}) {
            SendMessageW(
                control, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        }
        apply_theme();
        update_popup();
    }

    void apply_theme() {
        BOOL dark = dark_mode_;
        DwmSetWindowAttribute(
            popup_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        const auto theme =
            dark_mode_ ? L"DarkMode_Explorer" : L"Explorer";
        for (HWND control : {
                 GetDlgItem(popup_, kIdPreset80),
                 GetDlgItem(popup_, kIdPreset100),
                 ceiling_edit_,
                 hysteresis_edit_,
                 apply_button_}) {
            SetWindowTheme(control, theme, nullptr);
        }
    }

    void rebuild_popup_controls() {
        while (HWND child = GetTopWindow(popup_)) {
            DestroyWindow(child);
        }
        if (font_ != nullptr) {
            DeleteObject(font_);
            font_ = nullptr;
        }
        create_popup_controls();
    }

    void paint_popup() {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(popup_, &paint);
        RECT bounds{};
        GetClientRect(popup_, &bounds);
        const COLORREF background =
            dark_mode_ ? RGB(32, 32, 32) : RGB(248, 248, 248);
        const HBRUSH brush = CreateSolidBrush(background);
        FillRect(dc, &bounds, brush);
        DeleteObject(brush);

        RECT accent = bounds;
        accent.bottom = MulDiv(5, GetDpiForWindow(popup_), 96);
        const HBRUSH accent_brush =
            CreateSolidBrush(
                compatibility_.compatible
                    ? RGB(16, 124, 72)
                    : RGB(196, 106, 38));
        FillRect(dc, &accent, accent_brush);
        DeleteObject(accent_brush);
        EndPaint(popup_, &paint);
    }

    void update_popup() {
        if (popup_ == nullptr) {
            return;
        }
        const auto percentage =
            telemetry_.percentage
                ? std::format(L"{}%  •  {}", *telemetry_.percentage, state_text(telemetry_.state))
                : std::format(L"Percentage unavailable  •  {}", state_text(telemetry_.state));
        set_control_text(telemetry_line_, percentage);
        set_control_text(
            adapter_line_,
            telemetry_.adapter_connected
                ? (*telemetry_.adapter_connected
                    ? L"Adapter: Connected"
                    : L"Adapter: Disconnected")
                : L"Adapter: Unavailable");
        set_control_text(
            power_line_,
            L"Battery power: " + decimal_text(telemetry_.watts)
                + (telemetry_.watts ? L" W" : L""));
        set_control_text(
            energy_line_,
            L"Remaining energy: " + decimal_text(telemetry_.remaining_wh)
                + (telemetry_.remaining_wh ? L" Wh" : L""));
        set_control_text(
            runtime_line_, L"Runtime: " + runtime_text(telemetry_.runtime_seconds));
        set_control_text(
            compatibility_line_,
            (compatibility_.compatible
                ? L"Apply available: "
                : L"Apply disabled: ")
                + compatibility_.reason);

        if (settings_.last_ceiling && settings_.last_hysteresis) {
            set_control_text(
                last_request_line_,
                std::format(
                    L"Last requested: {}%, restart delta {} pt",
                    *settings_.last_ceiling,
                    *settings_.last_hysteresis));
        } else {
            set_control_text(
                last_request_line_,
                L"Last requested: Not recorded");
        }
        update_apply_state();
        InvalidateRect(popup_, nullptr, TRUE);
    }

    void update_apply_state() {
        if (ceiling_edit_ == nullptr || hysteresis_edit_ == nullptr) {
            return;
        }
        const auto ceiling =
            yoga::parse_positive_decimal(text_from_control(ceiling_edit_));
        const auto hysteresis =
            yoga::parse_positive_decimal(text_from_control(hysteresis_edit_));
        const bool valid =
            ceiling && hysteresis
            && yoga::validate_charge_values(*ceiling, *hysteresis).valid;
        EnableWindow(
            apply_button_,
            compatibility_.compatible && valid && writer_process_ == nullptr);
        if (writer_process_ != nullptr) {
            set_control_text(
                warning_line_,
                L"An elevated request is in progress.");
        } else if (valid && yoga::is_experimental(*ceiling, *hysteresis)) {
            set_control_text(
                warning_line_,
                L"Experimental: only 80/100 with hysteresis 5 are verified.");
        } else if (valid) {
            set_control_text(
                warning_line_,
                L"Verified preset combination. No firmware readback exists.");
        } else {
            set_control_text(
                warning_line_,
                L"Enter ceiling 1-100 and hysteresis 1-20 below the ceiling.");
        }
    }

    void apply_values() {
        refresh();
        if (!compatibility_.compatible) {
            MessageBoxW(
                popup_,
                compatibility_.reason.c_str(),
                L"Charge control unavailable",
                MB_OK | MB_ICONWARNING);
            return;
        }
        const auto ceiling =
            yoga::parse_positive_decimal(
                trim(text_from_control(ceiling_edit_)));
        const auto hysteresis =
            yoga::parse_positive_decimal(
                trim(text_from_control(hysteresis_edit_)));
        const auto validation =
            ceiling && hysteresis
                ? yoga::validate_charge_values(*ceiling, *hysteresis)
                : yoga::ValidationResult{false, L"Both values must be decimal integers."};
        if (!validation.valid) {
            MessageBoxW(
                popup_,
                validation.message.c_str(),
                L"Invalid charge request",
                MB_OK | MB_ICONWARNING);
            return;
        }
        if (yoga::is_experimental(*ceiling, *hysteresis)
            && MessageBoxW(
                popup_,
                L"This combination is experimental. Only 80/100 with a 5-point "
                L"hysteresis were verified by the source utility.\n\n"
                L"Continue and request the custom values?",
                L"Experimental charge setting",
                MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2)
                != IDYES) {
            return;
        }

        const auto parameters =
            std::format(
                L"--apply --limit {} --hysteresis {}",
                *ceiling,
                *hysteresis);
        std::vector<wchar_t> executable(32768);
        const DWORD length = GetModuleFileNameW(
            nullptr,
            executable.data(),
            static_cast<DWORD>(executable.size()));
        if (length == 0 || length >= executable.size()) {
            MessageBoxW(
                popup_,
                L"Could not locate the application executable.",
                L"Apply failed",
                MB_OK | MB_ICONERROR);
            return;
        }

        SHELLEXECUTEINFOW execute{
            .cbSize = sizeof(execute),
            .fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI,
            .lpVerb = L"runas",
            .lpFile = executable.data(),
            .lpParameters = parameters.c_str(),
            .nShow = SW_SHOWNORMAL,
        };
        if (!ShellExecuteExW(&execute)) {
            const DWORD error = GetLastError();
            if (error != ERROR_CANCELLED) {
                MessageBoxW(
                    popup_,
                    std::format(L"Could not launch the elevated writer (Win32 {}).", error).c_str(),
                    L"Apply failed",
                    MB_OK | MB_ICONERROR);
            }
            return;
        }
        if (execute.hProcess != nullptr) {
            writer_process_ = execute.hProcess;
            pending_ceiling_ = *ceiling;
            pending_hysteresis_ = *hysteresis;
            SetTimer(
                window_,
                kWriterTimer,
                kWriterPollIntervalMs,
                nullptr);
            update_apply_state();
            hide_popup();
        }
    }

    void finish_writer_if_complete() {
        if (writer_process_ == nullptr) {
            return;
        }
        if (WaitForSingleObject(writer_process_, 0) != WAIT_OBJECT_0) {
            return;
        }

        DWORD exit_code = 1;
        GetExitCodeProcess(writer_process_, &exit_code);
        CloseHandle(writer_process_);
        writer_process_ = nullptr;
        KillTimer(window_, kWriterTimer);
        if (exit_code == 0) {
            auto settings = settings_store_.load();
            settings.last_ceiling = pending_ceiling_;
            settings.last_hysteresis = pending_hysteresis_;
            if (!settings_store_.save(settings)) {
                MessageBoxW(
                    window_,
                    L"The driver completed the request, but its last-request "
                    L"values could not be saved for the current user.",
                    L"Yoga Battery",
                    MB_OK | MB_ICONERROR);
            } else {
                settings_ = settings;
            }
        }
        pending_ceiling_ = 0;
        pending_hysteresis_ = 0;
        update_popup();
    }

    void position_popup() {
        const UINT dpi = GetDpiForWindow(popup_);
        RECT bounds{};
        GetWindowRect(popup_, &bounds);
        const int width = bounds.right - bounds.left;
        const int height = bounds.bottom - bounds.top;
        POINT cursor{};
        GetCursorPos(&cursor);
        const HMONITOR monitor =
            MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{.cbSize = sizeof(info)};
        GetMonitorInfoW(monitor, &info);
        const int gap = MulDiv(12, dpi, 96);
        const int left =
            std::clamp(
                cursor.x - width / 2,
                info.rcWork.left + gap,
                info.rcWork.right - width - gap);
        const int top =
            std::clamp(
                cursor.y - height - gap,
                info.rcWork.top + gap,
                info.rcWork.bottom - height - gap);
        SetWindowPos(
            popup_,
            HWND_TOPMOST,
            left,
            top,
            0,
            0,
            SWP_NOSIZE | SWP_SHOWWINDOW);
    }

    void show_menu() {
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, kMenuOpen, L"Open");
        AppendMenuW(menu, MF_STRING, kMenuRefresh, L"Refresh");
        AppendMenuW(
            menu,
            MF_STRING | (settings_.start_with_windows ? MF_CHECKED : 0),
            kMenuStartup,
            L"Start with Windows");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kMenuAbout, L"About");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kMenuExit, L"Exit");

        POINT cursor{};
        GetCursorPos(&cursor);
        SetForegroundWindow(window_);
        const auto selection = TrackPopupMenu(
            menu,
            TPM_RIGHTBUTTON | TPM_RETURNCMD,
            cursor.x,
            cursor.y,
            0,
            window_,
            nullptr);
        DestroyMenu(menu);

        switch (selection) {
        case kMenuOpen:
            toggle_popup();
            break;
        case kMenuRefresh:
            refresh();
            break;
        case kMenuStartup:
            settings_.start_with_windows =
                !settings_.start_with_windows;
            if (!settings_store_.set_start_with_windows(
                    settings_.start_with_windows)) {
                MessageBoxW(
                    window_,
                    L"Windows startup registration could not be changed.",
                    L"Yoga Battery",
                    MB_OK | MB_ICONERROR);
                settings_.start_with_windows =
                    !settings_.start_with_windows;
            }
            break;
        case kMenuAbout:
            MessageBoxW(
                window_,
                L"Yoga Battery Tray 1.0\n\n"
                L"A lightweight native Windows tray utility for the supported "
                L"Lenovo 83ED. Charge values are last-requested values, not "
                L"firmware readback.\n\n"
                L"Independent project; not affiliated with Lenovo, Qualcomm, "
                L"or Microsoft.",
                L"About Yoga Battery",
                MB_OK | MB_ICONINFORMATION);
            break;
        case kMenuExit:
            finish_writer_if_complete();
            if (writer_process_ != nullptr) {
                MessageBoxW(
                    window_,
                    L"An elevated request is still in progress. Wait for its "
                    L"completion before exiting.",
                    L"Yoga Battery",
                    MB_OK | MB_ICONINFORMATION);
                break;
            }
            DestroyWindow(window_);
            break;
        default:
            break;
        }
    }

    HINSTANCE instance_;
    HWND window_ = nullptr;
    HWND popup_ = nullptr;
    HWND title_ = nullptr;
    HWND telemetry_line_ = nullptr;
    HWND adapter_line_ = nullptr;
    HWND power_line_ = nullptr;
    HWND energy_line_ = nullptr;
    HWND runtime_line_ = nullptr;
    HWND compatibility_line_ = nullptr;
    HWND last_request_line_ = nullptr;
    HWND warning_line_ = nullptr;
    HWND ceiling_edit_ = nullptr;
    HWND hysteresis_edit_ = nullptr;
    HWND apply_button_ = nullptr;
    HFONT font_ = nullptr;
    HANDLE writer_process_ = nullptr;
    int pending_ceiling_ = 0;
    int pending_hysteresis_ = 0;
    UINT explorer_restart_message_ = 0;
    bool dark_mode_ = system_uses_dark_mode();
    yoga::WindowsTelemetryProvider telemetry_provider_;
    yoga::UserSettingsStore settings_store_;
    yoga::UserSettings settings_;
    yoga::Telemetry telemetry_;
    yoga::CompatibilityDecision compatibility_;
};

int run_apply_mode(const yoga::ApplyArguments& arguments) {
    const auto fail = [&](const std::wstring& message) {
        MessageBoxW(
            nullptr,
            message.c_str(),
            L"Yoga Battery request failed",
            MB_OK | MB_ICONERROR);
        return 1;
    };
    if (arguments.mode != yoga::ApplyArguments::Mode::apply) {
        return fail(L"Invalid apply arguments.");
    }
    if (!yoga::is_process_elevated()) {
        return fail(L"The writer mode must be launched with elevation.");
    }

    yoga::WindowsRegistryReader registry;
    yoga::WindowsFileHasher hasher;
    const auto compatibility = yoga::check_compatibility(
        registry, hasher, yoga::windows_directory());
    if (!compatibility.compatible) {
        return fail(
            L"No request was sent. " + compatibility.reason);
    }

    try {
        const auto request = yoga::make_charge_request(
            arguments.ceiling, arguments.hysteresis);
        yoga::WindowsDeviceWriter writer;
        writer.write_charge_request(request);
    } catch (const std::exception& error) {
        std::string narrow(error.what());
        return fail(
            std::wstring(narrow.begin(), narrow.end()));
    }

    MessageBoxW(
        nullptr,
        std::format(
            L"The driver completed the request for {}% with a {}-point "
            L"restart delta.\n\n"
            L"This is not firmware readback. Confirm behavior by observing "
            L"where charging stops.",
            arguments.ceiling,
            arguments.hysteresis).c_str(),
        L"Yoga Battery request sent",
        MB_OK | MB_ICONINFORMATION);
    return 0;
}

}  // namespace

int WINAPI wWinMain(
    HINSTANCE instance,
    HINSTANCE,
    PWSTR,
    int) {
    INITCOMMONCONTROLSEX common_controls{
        .dwSize = sizeof(common_controls),
        .dwICC = ICC_WIN95_CLASSES,
    };
    InitCommonControlsEx(&common_controls);

    const auto arguments =
        yoga::parse_command_line(application_arguments());
    if (arguments.mode == yoga::ApplyArguments::Mode::invalid) {
        MessageBoxW(
            nullptr,
            arguments.error.c_str(),
            L"Yoga Battery",
            MB_OK | MB_ICONERROR);
        return 1;
    }
    if (arguments.mode == yoga::ApplyArguments::Mode::apply) {
        return run_apply_mode(arguments);
    }
    if (yoga::is_process_elevated()) {
        MessageBoxW(
            nullptr,
            L"The tray application must run without elevation. "
            L"Use the Apply button for a single elevated hardware request.",
            L"Yoga Battery",
            MB_OK | MB_ICONWARNING);
        return 1;
    }

    HANDLE mutex = CreateMutexW(
        nullptr, TRUE, kSingleInstanceMutex);
    if (mutex == nullptr) {
        return 1;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        return 0;
    }

    TrayApplication app(instance);
    if (!app.initialize()) {
        CloseHandle(mutex);
        return 1;
    }
    const int result = app.run();
    CloseHandle(mutex);
    return result;
}
