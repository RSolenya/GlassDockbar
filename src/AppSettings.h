#pragma once

#include "window/DesktopLayout.h"
#include <CornerSettings.h>
#include <GlassSettings.h>
#include <Settings.h>
#include <filesystem>

namespace glass {

struct AppSettings {
    Settings dock;
    SurfaceSettings glass;
    CornerSettings corners;
    window::DesktopOptions desktop;
    bool dockEnabled = true;
    bool shellGlass = true;
    bool explorerGlass = true;
    bool contextMenuGlass = true;
    bool notificationAboveTaskbar = true;
    bool dockCrystalGlass = true;

    bool operator==(const AppSettings&) const = default;
    bool HasEffects() const {
        return dockEnabled || shellGlass || explorerGlass || contextMenuGlass;
    }

    bool IsValid() const {
        return dock.IsValid() && glass.IsValid() && corners.IsValid() && std::isfinite(desktop.gap) &&
               desktop.gap >= 0 && desktop.gap <= 64 &&
               (desktop.mode == window::MaximizeMode::AboveDock ||
                desktop.mode == window::MaximizeMode::CoverDock ||
                desktop.mode == window::MaximizeMode::OverlayDock);
    }
};

std::filesystem::path ExecutablePath();
inline std::filesystem::path ExecutableDirectory() {
    return ExecutablePath().parent_path();
}
AppSettings LoadSettings(const std::filesystem::path& path);
void SaveSettings(const std::filesystem::path& path, const AppSettings& settings);

} // namespace glass
