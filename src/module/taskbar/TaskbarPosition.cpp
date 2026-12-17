#include "TaskbarPosition.h"
#include "diag/Log.h"
#include <algorithm>
#include <cmath>
#include <commctrl.h>

namespace glass {
namespace {

UINT RegionMessage() {
    static UINT message = RegisterWindowMessageW(L"GlassDockbar.TaskbarRegion");
    return message;
}

bool MonitorBounds(HWND window, RECT& bounds) {
    MONITORINFO monitor{sizeof(monitor), {}, {}, 0};
    if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) {
        return false;
    }
    bounds = monitor.rcMonitor;
    return true;
}

}

TaskbarPosition::~TaskbarPosition() {
    HRESULT hr = Restore();
    if (FAILED(hr)) {
        Log(L"Cannot restore taskbar position", hr);
    }
}

HRESULT TaskbarPosition::Apply(double bottomDistance, double height) {
    struct Enumeration {
        std::vector<HWND> windows;
        HRESULT result = S_OK;
    } found;
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND window, LPARAM data) -> BOOL {
            auto& found = *reinterpret_cast<Enumeration*>(data);
            wchar_t type[64]{};
            GetClassNameW(window, type, std::size(type));
            if (wcscmp(type, L"Shell_TrayWnd") && wcscmp(type, L"Shell_SecondaryTrayWnd")) {
                return TRUE;
            }
            try {
                found.windows.push_back(window);
                return TRUE;
            } catch (...) {
                found.result = E_OUTOFMEMORY;
                return FALSE;
            }
        },
        reinterpret_cast<LPARAM>(&found));
    if (FAILED(found.result)) {
        return found.result;
    }
    for (HWND handle : found.windows) {
        Window* state = nullptr;
        for (const auto& window : m_windows) {
            if (window->handle == handle) {
                state = window.get();
                break;
            }
        }
        if (!state) {
            auto window = std::make_unique<Window>(handle);
            RECT bounds{};
            if (!GetWindowRect(handle, &bounds))
                return HRESULT_FROM_WIN32(GetLastError());
            window->nativeHeight = (bounds.bottom - bounds.top) * 96.0 / GetDpiForWindow(handle);
            window->nativeRegion = CreateRectRgn(0, 0, 0, 0);
            if (!window->nativeRegion)
                return E_OUTOFMEMORY;
            int kind = GetWindowRgn(handle, window->nativeRegion);
            if (kind == ERROR) {
                DeleteObject(window->nativeRegion);
                window->nativeRegion = nullptr;
            } else {
                RECT region{}, full{0, 0, bounds.right - bounds.left, bounds.bottom - bounds.top};
                GetRgnBox(window->nativeRegion, &region);
                window->fullNativeRegion = kind == SIMPLEREGION && EqualRect(&region, &full);
            }
            state = window.get();
            m_windows.push_back(std::move(window));
            if (!SetWindowSubclass(handle, WindowProc, reinterpret_cast<UINT_PTR>(this),
                                   reinterpret_cast<DWORD_PTR>(state))) {
                m_windows.pop_back();
                return E_FAIL;
            }
        }
        int offset = static_cast<int>(std::lround(bottomDistance * GetDpiForWindow(handle) / 96.0));
        int previousOffset = state->offset;
        int previousHeight = state->height;
        state->offset = offset;
        state->height = static_cast<int>(std::lround(height * GetDpiForWindow(handle) / 96.0));
        if (state->hiding) {
            RECT current{};
            if (GetWindowRect(handle, &current) && current.bottom - current.top > 8)
                state->hiding = false;
        }
        HRESULT hr = Reposition(*state, previousOffset);
        if (FAILED(hr)) {
            state->offset = previousOffset;
            state->height = previousHeight;
            return hr;
        }
        hr = ScheduleRegion(*state, reinterpret_cast<UINT_PTR>(this));
        if (FAILED(hr))
            return hr;
    }
    return S_OK;
}

HRESULT TaskbarPosition::Reposition(Window& state, int previousOffset) {
    if (!state.handle || state.restoring || state.positioning || state.hiding ||
        !IsWindowVisible(state.handle)) {
        return S_OK;
    }
    RECT rect{}, monitor{};
    if (!GetWindowRect(state.handle, &rect) || !MonitorBounds(state.handle, monitor)) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    if (rect.bottom - rect.top <= 8) {
        return S_OK;
    }
    if (std::abs(rect.bottom - monitor.bottom) > 2 &&
        std::abs(rect.bottom + previousOffset - monitor.bottom) > 2) {
        return S_OK;
    }
    int top = monitor.bottom - state.height - state.offset;
    const bool hasWidth = rect.right > rect.left;
    if (hasWidth && rect.top == top && rect.bottom - rect.top == state.height) {
        return S_OK;
    }
    const RECT& horizontal = hasWidth ? rect : monitor;
    state.positioning = true;
    BOOL moved = SetWindowPos(state.handle, nullptr, horizontal.left, top, horizontal.right - horizontal.left,
                              state.height, SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER);
    state.positioning = false;
    return moved ? S_OK : HRESULT_FROM_WIN32(GetLastError());
}

HRESULT TaskbarPosition::ScheduleRegion(Window& state, UINT_PTR subclass) {
    if (state.restoring || state.changingRegion || state.regionPending || state.hiding)
        return S_OK;
    UINT message = RegionMessage();
    if (!message || !PostMessageW(state.handle, message, subclass, 0))
        return HRESULT_FROM_WIN32(GetLastError());
    state.regionPending = true;
    return S_OK;
}

HRESULT TaskbarPosition::ExpandRegion(Window& state) {
    if (state.restoring || state.positioning || state.changingRegion || state.hiding ||
        !IsWindowVisible(state.handle))
        return S_OK;
    RECT bounds{}, monitor{}, clip{};
    if (!GetWindowRect(state.handle, &bounds) || !MonitorBounds(state.handle, monitor))
        return HRESULT_FROM_WIN32(GetLastError());
    if (bounds.bottom - bounds.top <= 8)
        return S_OK;
    // Leave native auto-hide and intentionally empty regions alone.
    if (std::abs(bounds.bottom + state.offset - monitor.bottom) > 2)
        return S_OK;
    int kind = GetWindowRgnBox(state.handle, &clip);
    RECT full{0, 0, bounds.right - bounds.left, bounds.bottom - bounds.top};
    if (kind == NULLREGION || kind == ERROR || clip.bottom - clip.top <= 8 || clip.right - clip.left <= 8)
        return S_OK;
    HRGN region = CreateRectRgnIndirect(&full);
    if (!region)
        return E_OUTOFMEMORY;
    HRGN current = CreateRectRgn(0, 0, 0, 0);
    bool unchanged = current && GetWindowRgn(state.handle, current) != ERROR && EqualRgn(region, current);
    if (current)
        DeleteObject(current);
    if (unchanged) {
        DeleteObject(region);
        return S_OK;
    }
    // SetWindowRgn sends position messages too; suppress our own reentrant adjustments.
    state.changingRegion = true;
    BOOL changed = SetWindowRgn(state.handle, region, TRUE);
    state.changingRegion = false;
    if (!changed)
        DeleteObject(region);
    return changed ? S_OK : E_FAIL;
}

LRESULT CALLBACK TaskbarPosition::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                             UINT_PTR subclass, DWORD_PTR data) {
    auto& state = *reinterpret_cast<Window*>(data);
    if (message == RegionMessage() && wParam == subclass) {
        state.regionPending = false;
        HRESULT hr = ExpandRegion(state);
        if (FAILED(hr))
            Log(L"Cannot expand taskbar region", hr);
        return 0;
    }
    if (message == WM_WINDOWPOSCHANGING && !state.restoring) {
        const auto requested = *reinterpret_cast<WINDOWPOS*>(lParam);
        LRESULT result = DefSubclassProc(window, message, wParam, lParam);
        auto& position = *reinterpret_cast<WINDOWPOS*>(lParam);
        if (state.changingRegion) {
            position.flags |= SWP_NOMOVE | SWP_NOSIZE;
            return result;
        }
        if (position.flags & SWP_HIDEWINDOW) {
            state.hiding = true;
            return result;
        }
        RECT rect{}, monitor{};
        if (GetWindowRect(window, &rect) && MonitorBounds(window, monitor)) {
            int height = position.flags & SWP_NOSIZE ? rect.bottom - rect.top : position.cy;
            int bottom = (position.flags & SWP_NOMOVE ? rect.top : position.y) + height;
            int requestedHeight = requested.flags & SWP_NOSIZE ? rect.bottom - rect.top : requested.cy;
            int requestedBottom = (requested.flags & SWP_NOMOVE ? rect.top : requested.y) + requestedHeight;
            int liftedTop = monitor.bottom - state.height - state.offset;
            if (height <= 8 || requestedHeight <= 8) {
                state.hiding = true;
                return result;
            }
            if (rect.bottom - rect.top <= 8)
                state.hiding = false;
            if (!(requested.flags & SWP_NOMOVE)) {
                if (requested.y < rect.top)
                    state.hiding = false;
                else if (requested.y > rect.top &&
                         (requestedBottom > monitor.bottom + 2 || rect.top > liftedTop + 2)) {
                    state.hiding = true;
                    return result;
                }
            }
            if (state.hiding)
                return result;
            if (std::abs(bottom - monitor.bottom) <= 2 ||
                std::abs(bottom + state.offset - monitor.bottom) <= 2 ||
                std::abs(requestedBottom - monitor.bottom) <= 2 ||
                std::abs(requestedBottom + state.offset - monitor.bottom) <= 2) {
                bool unchanged = (position.flags & (SWP_NOMOVE | SWP_NOSIZE)) == (SWP_NOMOVE | SWP_NOSIZE) &&
                                 rect.top == liftedTop && rect.bottom - rect.top == state.height;
                if (!unchanged) {
                    if (position.flags & SWP_NOMOVE)
                        position.x = rect.left;
                    if (position.flags & SWP_NOSIZE)
                        position.cx = rect.right - rect.left;
                    if (position.cx <= 0) {
                        const RECT& horizontal = rect.right > rect.left ? rect : monitor;
                        position.x = horizontal.left;
                        position.cx = horizontal.right - horizontal.left;
                    }
                    position.cy = state.height;
                    position.y = liftedTop;
                    position.flags &= ~(SWP_NOMOVE | SWP_NOSIZE);
                }
            }
        }
        return result;
    } else if (message == WM_WINDOWPOSCHANGED) {
        LRESULT result = DefSubclassProc(window, message, wParam, lParam);
        HRESULT hr = Reposition(state, state.offset);
        if (SUCCEEDED(hr))
            hr = ScheduleRegion(state, subclass);
        if (FAILED(hr)) {
            Log(L"Cannot maintain taskbar position", hr);
        }
        return result;
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(window, WindowProc, subclass);
        state.handle = nullptr;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

HRESULT TaskbarPosition::Restore() {
    HRESULT result = S_OK;
    for (const auto& state : m_windows) {
        if (!state->handle) {
            continue;
        }
        HWND window = state->handle;
        RECT rect{}, monitor{};
        if (GetWindowRect(window, &rect) && MonitorBounds(window, monitor)) {
            int height = static_cast<int>(std::lround(state->nativeHeight * GetDpiForWindow(window) / 96.0));
            bool docked = rect.bottom - rect.top > 8 &&
                          (std::abs(rect.bottom + state->offset - monitor.bottom) <= 2 ||
                           std::abs(rect.bottom - monitor.bottom) <= 2);
            state->restoring = true;
            BOOL moved = SetWindowPos(window, nullptr, rect.left, docked ? monitor.bottom - height : rect.top,
                                      rect.right - rect.left, docked ? height : rect.bottom - rect.top,
                                      SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER);
            if (moved && !state->regionRestored) {
                if (state->fullNativeRegion)
                    SetRectRgn(state->nativeRegion, 0, 0, rect.right - rect.left, height);
                moved = SetWindowRgn(window, state->nativeRegion, TRUE);
                if (moved) {
                    state->nativeRegion = nullptr; // Ownership passes to Windows.
                    state->regionRestored = true;
                }
            }
            state->restoring = false;
            if (!moved) {
                result = HRESULT_FROM_WIN32(GetLastError());
                continue;
            }
        }
        if (!RemoveWindowSubclass(window, WindowProc, reinterpret_cast<UINT_PTR>(this))) {
            result = E_FAIL;
            continue;
        }
        state->handle = nullptr;
    }
    if (SUCCEEDED(result)) {
        m_windows.clear();
    }
    return result;
}

}
