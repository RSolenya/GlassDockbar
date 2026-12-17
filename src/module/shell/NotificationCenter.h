#pragma once
#include "module/xaml/PopupGlass.h"
#include "module/xaml/PopupPlacement.h"
#include "module/xaml/XamlHost.h"
#include <Settings.h>
#include <unordered_map>

namespace glass {

class NotificationCenter {
public:
    NotificationCenter(ElementRegistry& elements, std::function<void()> invalidate);
    ~NotificationCenter();
    static bool IsRootType(std::wstring_view type);
    HRESULT Apply(const Settings& settings, bool glass = true, bool avoidTaskbar = true,
                  bool dockEnabled = true);
    HRESULT Restore();
    unsigned Count() const {
        return m_page.Id() ? 1 : 0;
    }

private:
    HRESULT Attach(const Element& page);
    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                       UINT_PTR subclass, DWORD_PTR data);
    ElementRegistry& m_elements;
    std::function<void()> m_invalidate;
    PopupPlacement m_placement;
    Element m_page;
    XamlHost m_host;
    PropertyStore m_properties;
    SizeObserver m_size;
    std::unordered_map<ElementId, std::unique_ptr<PopupGlass>> m_surfaces;
    std::uint64_t m_subscription = 0;
};

}
