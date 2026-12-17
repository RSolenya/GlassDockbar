// MinGW aliases boolean and BYTE in an unused WinRT generic specialization.
#define ____FIReference_1_boolean_INTERFACE_DEFINED__
#include "MaterialSurface.h"
#include "PositionObserver.h"
#include "UiTasks.h"
#include "module/elements/Element.h"
#include "XamlGeometry.h"
#include "diag/Log.h"
#include <roapi.h>
#include <windows.ui.composition.interop.h>
#include <winstring.h>

namespace glass::materialxaml {
namespace c = ABI::Windows::UI::Composition;

struct Preview : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetElementVisual(xaml::IUIElement* element, c::IVisual** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetElementChildVisual(xaml::IUIElement* element,
                                                            c::IVisual** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetElementChildVisual(xaml::IUIElement* element, c::IVisual* value) = 0;
};
} // namespace glass::materialxaml

namespace glass {
using namespace materialxaml;

struct MaterialSurface::State {
    material::win32::LiveSurface live;
    ComPtr<Preview> preview;
    ComPtr<xaml::IUIElement> target;
    ComPtr<c::IVisual> visual;
    PositionObserver position;
    material::win32::SurfacePlacement placement;
    material::GlassStyle style;
    double offsetX = 0, offsetY = 0;
    std::function<void()> invalidate;
    bool active = true;
    HRESULT last = S_FALSE;

    HRESULT Attach(IInspectable* source) {
        if (!source)
            return E_POINTER;
        ComPtr<xaml::IUIElement> element;
        HRESULT hr =
            source->QueryInterface(xaml::UIElementId, reinterpret_cast<void**>(element.GetAddressOf()));
        if (FAILED(hr))
            return hr;
        constexpr IID previewId = {
            0x08c92b38, 0xec99, 0x4c55, {0xbc, 0x85, 0xa1, 0xc1, 0x80, 0xb2, 0x76, 0x46}};
        constexpr wchar_t type[] = L"Windows.UI.Xaml.Hosting.ElementCompositionPreview";
        HSTRING name = nullptr;
        hr = WindowsCreateString(type, std::size(type) - 1, &name);
        if (SUCCEEDED(hr)) {
            hr = RoGetActivationFactory(name, previewId, reinterpret_cast<void**>(preview.GetAddressOf()));
        }
        WindowsDeleteString(name);
        ComPtr<c::IVisual> parent, previous;
        if (SUCCEEDED(hr)) {
            hr = preview->GetElementChildVisual(element.Get(), previous.GetAddressOf());
        }
        if (SUCCEEDED(hr) && previous) {
            return HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
        }
        if (SUCCEEDED(hr)) {
            hr = preview->GetElementVisual(element.Get(), parent.GetAddressOf());
        }
        ComPtr<c::ICompositionObject> object;
        ComPtr<c::ICompositor> compositor;
        ComPtr<c::ICompositorInterop> interop;
        if (SUCCEEDED(hr)) {
            hr = parent.As(&object);
        }
        if (SUCCEEDED(hr)) {
            hr = object->get_Compositor(compositor.GetAddressOf());
        }
        if (SUCCEEDED(hr)) {
            hr = compositor.As(&interop);
        }
        ComPtr<c::ICompositionSurface> surface;
        ComPtr<c::ICompositionSurfaceBrush> surfaceBrush;
        ComPtr<c::ICompositionBrush> brush;
        ComPtr<c::ISpriteVisual> sprite;
        if (SUCCEEDED(hr)) {
            hr = interop->CreateCompositionSurfaceForSwapChain(live.SwapChain(), surface.GetAddressOf());
        }
        if (SUCCEEDED(hr)) {
            hr = compositor->CreateSurfaceBrushWithSurface(surface.Get(), surfaceBrush.GetAddressOf());
        }
        if (SUCCEEDED(hr)) {
            hr = surfaceBrush.As(&brush);
        }
        if (SUCCEEDED(hr)) {
            hr = compositor->CreateSpriteVisual(sprite.GetAddressOf());
        }
        if (SUCCEEDED(hr)) {
            hr = sprite->put_Brush(brush.Get());
        }
        if (SUCCEEDED(hr)) {
            hr = sprite.As(&visual);
        }
        if (SUCCEEDED(hr)) {
            hr = visual->put_Opacity(0);
        }
        if (SUCCEEDED(hr)) {
            hr = preview->SetElementChildVisual(element.Get(), visual.Get());
        }
        if (SUCCEEDED(hr)) {
            target = element;
        }
        return hr;
    }

    HRESULT Detach() {
        active = false;
        position.Reset();
        HRESULT hr = S_OK;
        if (target && preview) {
            ComPtr<c::IVisual> current;
            hr = preview->GetElementChildVisual(target.Get(), current.GetAddressOf());
            if (SUCCEEDED(hr) && current == visual) {
                hr = preview->SetElementChildVisual(target.Get(), nullptr);
            }
        }
        live.Stop();
        target.Reset();
        visual.Reset();
        preview.Reset();
        return hr == ElementExpired ? S_OK : hr;
    }
};

MaterialSurface::MaterialSurface(std::function<void()> invalidate) : m_invalidate(std::move(invalidate)) {}
MaterialSurface::~MaterialSurface() {
    Restore();
}

HRESULT MaterialSurface::Apply(IInspectable* target, const material::win32::SurfacePlacement& placement,
                               const material::GlassStyle& style, std::optional<PositionSource> position) {
    auto current = placement;
    current.matchDisplayRate = current.matchDisplayRate || position.has_value();
    if (position) {
        xaml::Point point{};
        HRESULT hr = PositionOf(position->element, point);
        if (FAILED(hr))
            return hr;
        current.x = point.x + position->offsetX;
        current.y = point.y + position->offsetY;
    }
    if (!m_state) {
        m_state = std::make_shared<State>();
        m_state->placement = current;
        m_state->style = style;
        m_state->offsetX = position ? position->offsetX : 0;
        m_state->offsetY = position ? position->offsetY : 0;
        m_state->invalidate = m_invalidate;
        std::weak_ptr<State> weak = m_state;
        DWORD thread = GetCurrentThreadId();
        HRESULT hr = m_state->live.Start(current, style, [weak, thread](HRESULT status) {
            UiTasks::Post(thread, [weak, status] {
                if (auto state = weak.lock(); state && state->active) {
                    if (state->visual)
                        state->visual->put_Opacity(status == S_OK ? 1.0f : 0.0f);
                    if (state->invalidate)
                        state->invalidate();
                }
            });
        });
        if (SUCCEEDED(hr)) {
            hr = m_state->Attach(target);
        }
        if (SUCCEEDED(hr) && position) {
            hr = m_state->position.Attach(position->element, [weak](xaml::Point point) {
                auto state = weak.lock();
                if (!state || !state->active)
                    return S_OK;
                auto next = state->placement;
                next.x = point.x + state->offsetX;
                next.y = point.y + state->offsetY;
                return state->live.Update(next, state->style);
            });
        }
        if (FAILED(hr)) {
            Restore();
            return hr;
        }
    }
    m_state->placement = current;
    m_state->style = style;
    m_state->offsetX = position ? position->offsetX : 0;
    m_state->offsetY = position ? position->offsetY : 0;
    HRESULT hr = m_state->live.Update(current, style);
    if (FAILED(hr)) {
        return hr;
    }
    HRESULT status = m_state->live.Status();
    if (status != m_state->last) {
        Log(status == S_OK ? L"Liquid glass surface ready" : L"Liquid glass using Acrylic fallback", status);
        m_state->last = status;
    }
    ABI::Windows::Foundation::Numerics::Vector2 size{static_cast<float>(placement.width),
                                                     static_cast<float>(placement.height)};
    hr = m_state->visual->put_Size(size);
    if (SUCCEEDED(hr)) {
        hr = m_state->visual->put_Opacity(status == S_OK ? 1.0f : 0.0f);
    }
    return FAILED(hr) ? hr : (status == S_OK ? S_OK : S_FALSE);
}

HRESULT MaterialSurface::Restore() {
    HRESULT hr = m_state ? m_state->Detach() : S_OK;
    m_state.reset();
    return hr;
}

} // namespace glass
