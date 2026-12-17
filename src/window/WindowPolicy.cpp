#include "WindowPolicy.h"
#include "PopupAnchor.h"
#include <cwchar>
#include <dwmapi.h>
#include <iterator>
#include <shellapi.h>

namespace glass::window {
namespace {

bool IsTaskbarAutoHide() {
    APPBARDATA data{};
    data.cbSize = sizeof(data);
    return (SHAppBarMessage(ABM_GETSTATE, &data) & ABS_AUTOHIDE) != 0;
}

bool Visible(HWND window) {
    DWORD cloaked = 0;
    return IsWindowVisible(window) && !IsIconic(window) &&
           SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && !cloaked;
}

bool Above(HWND window, HWND other) {
    for (HWND next = GetWindow(window, GW_HWNDPREV); next; next = GetWindow(next, GW_HWNDPREV)) {
        if (next == other)
            return false;
    }
    return true;
}

}

WindowRole ClassifyWindow(HWND window) {
    if (!window || !IsWindow(window))
        return WindowRole::Transient;
    HWND root = GetAncestor(window, GA_ROOT);
    wchar_t name[64]{};
    GetClassNameW(root, name, std::size(name));
    if (root == GetShellWindow() || root == GetDesktopWindow() || !wcscmp(name, L"Progman") ||
        !wcscmp(name, L"WorkerW"))
        return WindowRole::Desktop;
    LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
    LONG_PTR extended = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if (window != root || (style & WS_CHILD) || (extended & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) ||
        (!(extended & WS_EX_APPWINDOW) && GetWindow(window, GW_OWNER)) || !wcscmp(name, L"Shell_TrayWnd") ||
        !wcscmp(name, L"Shell_SecondaryTrayWnd"))
        return WindowRole::Transient;
    return WindowRole::Application;
}

bool IsFullscreen(HWND window, const RECT& monitor) {
    RECT rect{};
    LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
    bool borderless = !(style & (WS_CAPTION | WS_THICKFRAME));
    wchar_t name[64]{};
    GetClassNameW(window, name, std::size(name));
    if (IsZoomed(window) && !wcscmp(name, L"CabinetWClass"))
        return false;
    return ClassifyWindow(window) == WindowRole::Application && (!IsZoomed(window) || borderless) &&
           Visible(window) && GetWindowRect(window, &rect) && rect.left <= monitor.left &&
           rect.top <= monitor.top && rect.right >= monitor.right && rect.bottom >= monitor.bottom;
}

LayerTarget ResolveDockLayer(HWND foreground, HMONITOR monitor, MaximizeMode mode) {
    struct Overlay {
        HMONITOR monitor;
        HWND window = nullptr;
    } overlay{monitor};
    EnumWindows(
        [](HWND window, LPARAM context) -> BOOL {
            auto& overlay = *reinterpret_cast<Overlay*>(context);
            if (GetPropW(window, ScreenPanelOverlay) && Visible(window) &&
                MonitorFromWindow(window, MONITOR_DEFAULTTONULL) == overlay.monitor) {
                overlay.window = window;
                return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&overlay));
    if (overlay.window)
        return {LayerPlacement::Behind, overlay.window, GetWindowThreadProcessId(overlay.window, nullptr)};
    if (!foreground || !Visible(foreground))
        return {};
    auto role = ClassifyWindow(foreground);
    if (role == WindowRole::Transient)
        return {};
    LayerTarget target{LayerPlacement::Topmost};
    if (role == WindowRole::Desktop || MonitorFromWindow(foreground, MONITOR_DEFAULTTONULL) != monitor)
        return target;
    MONITORINFO info{sizeof(info), {}, {}, 0};
    bool coverMaximized = mode == MaximizeMode::CoverDock && !IsTaskbarAutoHide();
    if (GetMonitorInfoW(monitor, &info) &&
        ((coverMaximized && IsZoomed(foreground)) || IsFullscreen(foreground, info.rcMonitor)))
        target = {LayerPlacement::Behind, foreground, GetWindowThreadProcessId(foreground, nullptr)};
    return target;
}

HRESULT WindowLayer::Apply(HWND window, const LayerTarget& target) {
    if (!IsWindow(window))
        return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    bool topmost = (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    HWND foreground = GetForegroundWindow();
    bool covered = target.placement == LayerPlacement::Topmost && foreground && foreground != window &&
                   Visible(foreground) && !(GetWindowLongPtrW(foreground, GWL_EXSTYLE) & WS_EX_TOPMOST) &&
                   MonitorFromWindow(foreground, MONITOR_DEFAULTTONULL) ==
                       MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) &&
                   !Above(window, foreground);
    if (m_window == window && m_target == target &&
        (target.placement == LayerPlacement::None ||
         (target.placement == LayerPlacement::Behind && !Above(window, target.window)) ||
         (target.placement == LayerPlacement::Topmost && topmost && !covered)))
        return S_FALSE;
    constexpr UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS;
    if (target.placement == LayerPlacement::Behind) {
        if (!target.window || GetWindowThreadProcessId(target.window, nullptr) != target.thread)
            return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
        bool targetTopmost = (GetWindowLongPtrW(target.window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        if (topmost && !targetTopmost && !SetWindowPos(window, HWND_NOTOPMOST, 0, 0, 0, 0, flags))
            return HRESULT_FROM_WIN32(GetLastError());
        if (Above(window, target.window) && !SetWindowPos(window, target.window, 0, 0, 0, 0, flags))
            return HRESULT_FROM_WIN32(GetLastError());
    } else if (target.placement == LayerPlacement::Topmost && (!topmost || covered) &&
               !SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, flags)) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    // Native reorder notifications must not reapply an unchanged layer decision.
    m_window = window;
    m_target = target;
    return S_OK;
}

}
