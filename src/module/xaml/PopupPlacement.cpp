#include "PopupPlacement.h"
#include "window/PopupAnchor.h"
#include <algorithm>
#include <cmath>
#include <commctrl.h>
#include <cstdint>
#include <cwchar>
#include <iterator>
#include <utility>

namespace glass {
namespace {

constexpr wchar_t DockSpanProperty[] = L"GlassDockbar.DockSpan";

int ScreenRightBottom(HMONITOR monitorHandle, const MONITORINFO& monitor, const std::optional<POINT>& anchor,
                      int panelWidth, int gap) {
    int edgeBottom = monitor.rcMonitor.bottom - gap;
    int panelLeft = monitor.rcMonitor.right - gap - std::max(panelWidth, 0);
    struct TraySearch {
        HMONITOR monitor;
        int panelLeft;
        int gap;
        int top;
        bool overlapsRight;
    } search{monitorHandle, panelLeft, gap, monitor.rcMonitor.bottom, false};
    EnumWindows(
        [](HWND window, LPARAM data) -> BOOL {
            auto& search = *reinterpret_cast<TraySearch*>(data);
            if (!IsWindowVisible(window))
                return TRUE;
            wchar_t type[64]{};
            GetClassNameW(window, type, std::size(type));
            if (wcscmp(type, L"Shell_TrayWnd") && wcscmp(type, L"Shell_SecondaryTrayWnd"))
                return TRUE;
            if (MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) != search.monitor)
                return TRUE;
            RECT rect{};
            if (!GetWindowRect(window, &rect) || rect.bottom - rect.top <= 8)
                return FALSE;
            search.top = std::min(search.top, static_cast<int>(rect.top));
            auto packed = reinterpret_cast<std::uint64_t>(GetPropW(window, DockSpanProperty));
            if (packed) {
                LONG clientRight = static_cast<std::int32_t>(static_cast<std::uint32_t>(packed >> 32));
                POINT rightPt{clientRight, 0};
                if (ClientToScreen(window, &rightPt))
                    search.overlapsRight = rightPt.x > search.panelLeft - search.gap;
            } else {
                search.overlapsRight = rect.right > search.panelLeft - search.gap;
            }
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&search));
    if (!search.overlapsRight)
        return edgeBottom;
    int bottom = std::min<int>(monitor.rcWork.bottom - gap, search.top - gap);
    if (anchor && anchor->y > monitor.rcMonitor.top && anchor->y < monitor.rcMonitor.bottom)
        bottom = std::min(bottom, static_cast<int>(anchor->y) - gap);
    return bottom;
}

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
    }
    auto anchor = window::PopupAnchor::Read(m_monitor);
    MONITORINFO monitor{sizeof(monitor), {}, {}, 0};
    if ((!anchor && m_placement == Placement::AboveDock) || !GetMonitorInfoW(m_monitor, &monitor))
        return Restore();
    double scale = GetDpiForWindow(m_window) / 96.0;
    int gap = static_cast<int>(std::lround(8 * scale));
    int panelWidth = static_cast<int>(std::lround(bounds.width * scale));
    int bottom = m_placement == Placement::ScreenRight
                     ? ScreenRightBottom(m_monitor, monitor, anchor, panelWidth, gap)
                     : std::min(monitor.rcWork.bottom, anchor->y - gap);
    int top = m_placement == Placement::ScreenRight ? monitor.rcMonitor.top + gap : monitor.rcWork.top;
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
    m_width = panelWidth;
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
    auto anchor = window::PopupAnchor::Read(m_monitor);
    MONITORINFO monitor{sizeof(monitor), {}, {}, 0};
    RECT rect{}, client{};
    POINT origin{};
    if ((!anchor && m_placement == Placement::AboveDock) || !GetMonitorInfoW(m_monitor, &monitor) ||
        !GetWindowRect(m_window, &rect) || !GetClientRect(m_window, &client) ||
        !ClientToScreen(m_window, &origin))
        return false;
    int height = position.flags & SWP_NOSIZE ? rect.bottom - rect.top : position.cy;
    int width = position.flags & SWP_NOSIZE ? rect.right - rect.left : position.cx;
    int bottomFrame = rect.bottom - origin.y - client.bottom;
    int gap = MulDiv(8, GetDpiForWindow(m_window), 96);
    int bottom = m_placement == Placement::ScreenRight
                     ? ScreenRightBottom(m_monitor, monitor, anchor, m_width, gap)
                     : std::min(monitor.rcWork.bottom, anchor->y - gap);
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
            self.m_native = {position.x, position.y, position.x + 1, position.y + 1};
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
