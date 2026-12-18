#include "PopupPlacement.h"
#include "window/PopupAnchor.h"
#include <algorithm>
#include <cmath>
#include <commctrl.h>
#include <utility>

namespace glass {

void PopupPlacement::SetBottomReserve(double dip) {
    if (m_bottomReserve == dip)
        return;
    m_bottomReserve = dip;
    m_limits.RestoreAll();
}

HRESULT PopupPlacement::Apply(const XamlHost& host, const Element& panel, ElementBounds bounds, bool center) {
    if (!host.window || bounds.height <= 0)
        return S_OK;
    if (m_window != host.window) {
        HRESULT hr = Restore();
        if (FAILED(hr))
            return hr;
        if (!SetWindowSubclass(host.window, WindowProc, reinterpret_cast<UINT_PTR>(this),
                               reinterpret_cast<DWORD_PTR>(this)))
            return E_FAIL;
        m_window = host.window;
        GetWindowRect(m_window, &m_native);
        m_monitor = MonitorFromWindow(m_window, MONITOR_DEFAULTTONEAREST);
        hr = m_size.Attach(panel, m_invalidate);
        if (FAILED(hr))
            return hr;
    } else {
        m_monitor = MonitorFromWindow(m_window, MONITOR_DEFAULTTONEAREST);
    }
    auto anchor = window::PopupAnchor::Read(m_monitor);
    MONITORINFO monitor{sizeof(monitor), {}, {}, 0};
    if ((!anchor && m_placement == Placement::AboveDock) || !GetMonitorInfoW(m_monitor, &monitor))
        return Restore();
    double scale = GetDpiForWindow(m_window) / 96.0;
    int gap = static_cast<int>(std::lround(8 * scale));
    int workReserve = static_cast<int>(monitor.rcMonitor.bottom - monitor.rcWork.bottom);
    int reserve = m_bottomReserve > 0
                      ? std::max(static_cast<int>(std::lround(m_bottomReserve * scale)), workReserve)
                      : 0;
    int bottom = m_placement == Placement::ScreenRight
                     ? static_cast<int>(monitor.rcMonitor.bottom) - reserve - gap
                     : std::min<int>(monitor.rcWork.bottom, anchor->y - gap);
    int top = m_placement == Placement::ScreenRight ? static_cast<int>(monitor.rcMonitor.top) + gap
                                                    : static_cast<int>(monitor.rcWork.top);
    double available = std::max(1.0, (bottom - top) / scale);
    // Limit the layout itself so tall menus keep their footer and scroll their content.
    if (bounds.height > available || m_limits.Count()) {
        ElementSize size;
        HRESULT hr = panel.Size(size);
        if (SUCCEEDED(hr))
            hr = m_limits.Ensure(panel, L"FrameworkElement.MaxHeight",
                                 std::to_wstring(std::max(1.0, size.height + available - bounds.height)));
        if (FAILED(hr))
            return hr;
    }
    RECT client{};
    POINT origin{};
    GetClientRect(m_window, &client);
    MapWindowPoints(host.island, m_window, &origin, 1);
    m_center = center;
    m_left = origin.x + static_cast<int>(std::lround(bounds.x * scale));
    m_width = static_cast<int>(std::lround(bounds.width * scale));
    m_right = client.right - origin.x - static_cast<int>(std::lround((bounds.x + bounds.width) * scale));
    m_bottom = client.bottom - origin.y - static_cast<int>(std::lround((bounds.y + bounds.height) * scale));
    m_measured = true;
    if (IsWindowVisible(m_window)) {
        WINDOWPOS position{
            m_window, nullptr, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOSIZE | SWP_NOMOVE};
        RECT current{};
        if (Position(position) && GetWindowRect(m_window, &current) &&
            (position.x != current.left || position.y != current.top)) {
            m_moving = true;
            SetWindowPos(m_window, nullptr, position.x, position.y, 0, 0, position.flags);
            m_moving = false;
        }
    }
    return S_OK;
}

bool PopupPlacement::Position(WINDOWPOS& position) {
    if (!m_measured || m_moving)
        return false;
    RECT rect{}, client{};
    POINT origin{};
    if (!GetWindowRect(m_window, &rect) || !GetClientRect(m_window, &client) ||
        !ClientToScreen(m_window, &origin))
        return false;
    int height = position.flags & SWP_NOSIZE ? rect.bottom - rect.top : position.cy;
    int width = position.flags & SWP_NOSIZE ? rect.right - rect.left : position.cx;
    if (!(position.flags & SWP_NOMOVE)) {
        RECT target{position.x, position.y, position.x + std::max(1, width),
                    position.y + std::max(1, height)};
        m_monitor = MonitorFromRect(&target, MONITOR_DEFAULTTONEAREST);
    } else {
        m_monitor = MonitorFromWindow(m_window, MONITOR_DEFAULTTONEAREST);
    }
    auto anchor = window::PopupAnchor::Read(m_monitor);
    MONITORINFO monitor{sizeof(monitor), {}, {}, 0};
    if ((!anchor && m_placement == Placement::AboveDock) || !GetMonitorInfoW(m_monitor, &monitor))
        return false;
    int bottomFrame = rect.bottom - origin.y - client.bottom;
    double scale = GetDpiForWindow(m_window) / 96.0;
    int gap = MulDiv(8, GetDpiForWindow(m_window), 96);
    int workReserve = static_cast<int>(monitor.rcMonitor.bottom - monitor.rcWork.bottom);
    int reserve = m_bottomReserve > 0
                      ? std::max(static_cast<int>(std::lround(m_bottomReserve * scale)), workReserve)
                      : 0;
    int bottom = m_placement == Placement::ScreenRight
                     ? static_cast<int>(monitor.rcMonitor.bottom) - reserve - gap
                     : std::min<int>(monitor.rcWork.bottom, anchor->y - gap);
    if (position.flags & SWP_NOMOVE)
        position.x = rect.left;
    if (m_placement == Placement::ScreenRight)
        position.x = monitor.rcMonitor.right - gap - width + (rect.right - origin.x - client.right) + m_right;
    else if (m_center)
        position.x =
            window::PlaceAbove(*anchor, {m_width, 1}, monitor.rcWork, 0).x - m_left - (origin.x - rect.left);
    position.y = bottom - height + bottomFrame + m_bottom;
    position.flags &= ~SWP_NOMOVE;
    return true;
}

HRESULT PopupPlacement::Restore() {
    m_size.Reset();
    HWND window = std::exchange(m_window, nullptr);
    if (window)
        RemoveWindowSubclass(window, WindowProc, reinterpret_cast<UINT_PTR>(this));
    HRESULT hr = m_limits.RestoreAll();
    if (window && m_measured)
        SetWindowPos(window, nullptr, m_native.left, m_native.top, 0, 0,
                     SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOSIZE);
    m_measured = false;
    return hr;
}

LRESULT CALLBACK PopupPlacement::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                            UINT_PTR subclass, DWORD_PTR data) {
    auto& self = *reinterpret_cast<PopupPlacement*>(data);
    LRESULT result = DefSubclassProc(window, message, wParam, lParam);
    if (message == WM_WINDOWPOSCHANGING && !self.m_moving) {
        auto& position = *reinterpret_cast<WINDOWPOS*>(lParam);
        if (!(position.flags & SWP_NOMOVE)) {
            RECT current{};
            GetWindowRect(window, &current);
            LONG w = (position.flags & SWP_NOSIZE) ? std::max<LONG>(1, current.right - current.left)
                                                   : std::max<LONG>(1, position.cx);
            LONG h = (position.flags & SWP_NOSIZE) ? std::max<LONG>(1, current.bottom - current.top)
                                                   : std::max<LONG>(1, position.cy);
            self.m_native = {position.x, position.y, position.x + w, position.y + h};
            self.m_monitor = MonitorFromRect(&self.m_native, MONITOR_DEFAULTTONEAREST);
        }
        if (!(position.flags & SWP_NOMOVE) || !(position.flags & SWP_NOSIZE) ||
            (position.flags & SWP_SHOWWINDOW))
            self.Position(position);
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(window, WindowProc, subclass);
        self.m_window = nullptr;
        self.m_measured = false;
    }
    return result;
}

}
