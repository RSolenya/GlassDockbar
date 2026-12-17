#pragma once
#include "SizeObserver.h"
#include "XamlHost.h"
#include "module/elements/PropertyStore.h"

namespace glass {

// Positions the native host from the visible XAML panel, excluding transparent host margins.
class PopupPlacement {
public:
    enum class Placement { AboveDock, ScreenRight };
    explicit PopupPlacement(std::function<void()> invalidate, Placement placement = Placement::AboveDock)
        : m_invalidate(std::move(invalidate)), m_placement(placement) {}
    ~PopupPlacement() {
        Restore();
    }
    void SetBottomReserve(double dip);
    HRESULT Apply(const XamlHost& host, const Element& panel, ElementBounds bounds, bool center = false);
    HRESULT Restore();

private:
    bool Position(WINDOWPOS& position);
    static LRESULT CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    std::function<void()> m_invalidate;
    Placement m_placement;
    PropertyStore m_limits;
    SizeObserver m_size;
    HWND m_window = nullptr;
    HMONITOR m_monitor = nullptr;
    RECT m_native{};
    double m_bottomReserve = 0;
    int m_bottom = 0;
    int m_right = 0;
    int m_left = 0, m_width = 0;
    bool m_center = false;
    bool m_moving = false;
    bool m_measured = false;
};

}
