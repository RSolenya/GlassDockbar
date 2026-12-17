#include "StartMenu.h"
#include "material/Appearance.h"
#include "material/SurfaceStyle.h"
#include "diag/Log.h"
#include <commctrl.h>

namespace glass {

bool StartMenu::IsRootType(std::wstring_view type) {
    return type == L"StartMenu.StartBlendedFlexFrame";
}

StartMenu::StartMenu(ElementRegistry& elements, std::function<void()> invalidate)
    : m_elements(elements), m_invalidate(std::move(invalidate)), m_placement(m_invalidate) {
    m_subscription = elements.Subscribe([this](auto change, const auto& element) {
        if (change != ElementChange::Removing)
            return;
        m_properties.Retire(element);
        if (m_surface && element.Id() == m_panel.Id())
            m_surface->Retire(element);
        if (m_companionSurface && element.Id() == m_companion.Id())
            m_companionSurface->Retire(element);
    });
}

StartMenu::~StartMenu() {
    m_elements.Unsubscribe(m_subscription);
    HRESULT hr = Restore();
    if (FAILED(hr))
        Log(L"Cannot restore Start menu", hr);
}

HRESULT StartMenu::Attach(const Element& frame, const Element& panel) {
    HRESULT hr = ResolveXamlHost(m_elements, frame, m_host);
    if (hr != S_OK)
        return hr;
    if (!SetWindowSubclass(m_host.window, WindowProc, reinterpret_cast<UINT_PTR>(this),
                           reinterpret_cast<DWORD_PTR>(this)))
        return E_FAIL;
    m_panel = panel;
    m_surface = std::make_unique<PopupGlass>(panel, m_invalidate);
    Log(L"Start menu host attached");
    return S_OK;
}

HRESULT StartMenu::Apply(const Settings&, bool glass) {
    HRESULT hr = m_properties.RestoreRetired();
    if (FAILED(hr))
        return hr;
    auto frames = m_elements.Find({L"StartMenu.StartBlendedFlexFrame", L""});
    if (frames.empty())
        return Restore();
    auto panels = m_elements.Find({L"Windows.UI.Xaml.Controls.Grid", L"MainMenu", frames.front().Id()});
    if (panels.empty())
        return Restore();
    if (m_panel.Id() != panels.front().Id() || !m_host.window) {
        hr = Restore();
        if (SUCCEEDED(hr))
            hr = Attach(frames.front(), panels.front());
        if (hr != S_OK)
            return hr;
    }
    ElementBounds bounds;
    hr = m_elements.LayoutBounds(m_panel, bounds);
    if (SUCCEEDED(hr))
        hr = m_placement.Apply(m_host, m_panel, bounds);
    if (FAILED(hr))
        return hr;
    if (!glass) {
        m_surface->Restore();
        m_companionSize.Reset();
        m_companionSurface.reset();
        m_companion = {};
        return m_properties.RestoreAll();
    }
    auto style = material::ShellStyle(GlassComponent::Start);
    double radius = material::CornerRadius(SurfaceCorner::Start);
    auto radiusText = std::to_wstring(radius);
    auto styleBorders = [&](ElementId rootId) -> HRESULT {
        for (auto name : {L"AcrylicBorder", L"AcrylicOverlay"}) {
            for (const auto& border : m_elements.Find({L"Windows.UI.Xaml.Controls.Border", name, rootId})) {
                HRESULT borderHr = m_properties.Ensure(border, L"Border.Background", L"Transparent");
                if (SUCCEEDED(borderHr))
                    borderHr = m_properties.Ensure(border, L"Border.BorderBrush", L"Transparent");
                if (SUCCEEDED(borderHr))
                    borderHr = m_properties.Ensure(border, L"Border.BorderThickness", L"0");
                if (SUCCEEDED(borderHr))
                    borderHr = m_properties.Ensure(border, L"Border.CornerRadius", radiusText);
                if (FAILED(borderHr))
                    return borderHr;
            }
        }
        return S_OK;
    };
    for (auto name : {L"StartDropShadow", L"RootGridDropShadow", L"DropShadow", L"RightCompanionDropShadow",
                      L"LeftCompanionDropShadow", L"CompanionDropShadow"}) {
        for (const auto& shadow :
             m_elements.Find({L"Windows.UI.Xaml.Controls.Border", name, frames.front().Id()})) {
            hr = m_properties.Ensure(shadow, L"Border.CornerRadius", radiusText);
            if (FAILED(hr))
                return hr;
        }
    }
    hr = m_surface->Apply(m_host.window, m_host.island, radius, bounds, style);
    if (FAILED(hr))
        return hr;
    hr = styleBorders(m_panel.Id());
    if (FAILED(hr))
        return hr;
    for (const auto& search : m_elements.Find({L"StartMenu.SearchBoxToggleButton", L"", m_panel.Id()})) {
        for (const auto& border :
             m_elements.Find({L"Windows.UI.Xaml.Controls.Border", L"BorderElement", search.Id()})) {
            hr = m_properties.Ensure(border, L"UIElement.Opacity", L"0.25");
            if (FAILED(hr))
                return hr;
        }
    }
    auto companions =
        m_elements.Find({L"Windows.UI.Xaml.Controls.Grid", L"CompanionRoot", frames.front().Id()});
    Element companion = companions.empty() ? Element{} : companions.front();
    ElementSize companionSize{};
    ElementBounds companionBounds{};
    bool companionVisible = companion.Id() && SUCCEEDED(companion.Size(companionSize)) &&
                            companionSize.width > 0 && companionSize.height > 0 &&
                            SUCCEEDED(m_elements.LayoutBounds(companion, companionBounds)) &&
                            companionBounds.width > 0 && companionBounds.height > 0;
    if (!companionVisible) {
        m_companionSize.Reset();
        m_companionSurface.reset();
        m_companion = {};
    } else {
        if (m_companion.Id() != companion.Id() || !m_companionSurface) {
            m_companionSize.Reset();
            m_companionSurface.reset();
            m_companion = companion;
            m_companionSurface = std::make_unique<PopupGlass>(m_companion, m_invalidate);
            m_companionSize.Attach(m_companion, m_invalidate);
        }
        HRESULT companionHr =
            m_companionSurface->Apply(m_host.window, m_host.island, radius, companionBounds, style);
        if (SUCCEEDED(companionHr))
            companionHr = styleBorders(m_companion.Id());
        if (FAILED(companionHr)) {
            Log(L"Cannot style Start menu companion", companionHr);
            m_companionSize.Reset();
            m_companionSurface.reset();
            m_companion = {};
        }
    }
    return S_OK;
}

HRESULT StartMenu::Restore() {
    HRESULT placement = m_placement.Restore();
    m_companionSize.Reset();
    auto companionSurface = std::move(m_companionSurface);
    companionSurface.reset();
    auto surface = std::move(m_surface);
    surface.reset();
    HRESULT hr = m_properties.RestoreAll();
    if (m_host.window)
        RemoveWindowSubclass(m_host.window, WindowProc, reinterpret_cast<UINT_PTR>(this));
    m_host = {};
    m_panel = {};
    m_companion = {};
    return FAILED(placement) ? placement : hr;
}

LRESULT CALLBACK StartMenu::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                       UINT_PTR subclass, DWORD_PTR data) {
    auto* self = reinterpret_cast<StartMenu*>(data);
    LRESULT result = DefSubclassProc(window, message, wParam, lParam);
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(window, WindowProc, subclass);
        self->m_host = {};
    }
    if (message == WM_SHOWWINDOW || message == WM_WINDOWPOSCHANGED || message == WM_DPICHANGED ||
        message == WM_NCDESTROY) {
        try {
            self->m_invalidate();
        } catch (...) {
            Log(L"Cannot update Start menu", E_FAIL);
        }
    }
    return result;
}

}
