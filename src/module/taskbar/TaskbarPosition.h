#pragma once

#include <memory>
#include <vector>
#include <windows.h>

namespace glass {

class TaskbarPosition {
public:
    ~TaskbarPosition();
    HRESULT Apply(double bottomDistance, double height);
    HRESULT Restore();

private:
    struct Window {
        explicit Window(HWND window) : handle(window) {}
        ~Window() {
            if (nativeRegion)
                DeleteObject(nativeRegion);
        }
        Window(const Window&) = delete;
        Window& operator=(const Window&) = delete;
        HWND handle;
        int offset = 0;
        int height = 0;
        double nativeHeight = 48.0;
        int lastRequestedY = 0;
        bool hasRequestedY = false;
        bool restoring = false;
        bool positioning = false;
        bool hiding = false;
        bool sliding = false;
        HRGN nativeRegion = nullptr;
        bool fullNativeRegion = false;
        bool regionRestored = false;
        bool changingRegion = false;
        bool regionPending = false;
    };
    static HRESULT Reposition(Window& state, int previousOffset);
    static HRESULT ExpandRegion(Window& state);
    static HRESULT ScheduleRegion(Window& state, UINT_PTR subclass);
    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                       UINT_PTR subclass, DWORD_PTR data);
    std::vector<std::unique_ptr<Window>> m_windows;
};

}
