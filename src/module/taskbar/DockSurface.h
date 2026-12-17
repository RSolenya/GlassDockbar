#pragma once
#include "window/PopupAnchor.h"

#include "module/xaml/MaterialSurface.h"
#include "module/xaml/PanelChild.h"
#include "module/xaml/SizeObserver.h"
#include <Settings.h>
#include <memory>

namespace glass {

class DockSurface {
public:
    ~DockSurface();
    explicit DockSurface(std::function<void()> invalidate = {});
    DockSurface(const DockSurface&) = delete;
    DockSurface& operator=(const DockSurface&) = delete;
    static void SetCrystalMode(bool enabled);
    HRESULT Apply(const Element& parent, const Element& tray, const Settings& settings, double width,
                  double height, HWND host = nullptr, bool showSeparator = true);
    HRESULT Restore();
    void Anchor(const Element& button, HWND host = nullptr);

private:
    struct Shadow;
    PanelChild m_surface;
    PanelChild m_separator;
    SizeObserver m_size;
    MaterialSurface m_material;
    window::PopupAnchor m_anchor;
    std::function<void()> m_invalidate;
    std::unique_ptr<Shadow> m_shadow;
    double m_height = -1;
    double m_width = -1;
    double m_radius = -1;
    bool m_liquid = false;
    bool m_materialFailed = false;
};

} // namespace glass
