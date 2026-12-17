#include "AppSettings.h"
#include <algorithm>
#include <cerrno>
#include <cwchar>
#include <stdexcept>
#include <system_error>
#include <windows.h>

namespace glass {
namespace {

std::wstring Read(const std::filesystem::path& path, const wchar_t* key, const wchar_t* fallback,
                  const wchar_t* section = L"Dock") {
    wchar_t value[128]{};
    DWORD length = GetPrivateProfileStringW(section, key, fallback, value, std::size(value), path.c_str());
    if (length == std::size(value) - 1) {
        throw std::runtime_error("Configuration value is too long");
    }
    return value;
}

double ReadNumber(const std::filesystem::path& path, const wchar_t* key, const wchar_t* fallback,
                  const wchar_t* section = L"Dock") {
    auto text = Read(path, key, fallback, section);
    wchar_t* end = nullptr;
    errno = 0;
    double value = std::wcstod(text.c_str(), &end);
    if (errno || end == text.c_str() || *end) {
        throw std::runtime_error("Invalid numeric configuration value");
    }
    return value;
}

std::uint32_t ReadColor(const std::wstring& text, const char* error) {
    if (text.size() != 7 || text.front() != L'#' ||
        text.find_first_not_of(L"0123456789abcdefABCDEF", 1) != std::wstring::npos)
        throw std::runtime_error(error);
    return std::stoul(text.substr(1), nullptr, 16);
}

bool ReadFeature(const std::filesystem::path& path, const wchar_t* key, bool fallback = true) {
    auto value = Read(path, key, fallback ? L"1" : L"0", L"Features");
    if (value != L"0" && value != L"1")
        throw std::runtime_error("Feature switches must be 0 or 1");
    return value == L"1";
}

GlassSettings ReadGlass(const std::filesystem::path& path, const wchar_t* section,
                        GlassSettings fallback = {}) {
    auto settings = fallback;
    auto mask = Read(path, L"MaskColor", L"", section);
    if (!mask.empty())
        settings.maskColor =
            mask == L"auto" ? GlassSettings::AutoColor : ReadColor(mask, "Invalid glass color");
    auto number = [&](const wchar_t* key, double current, double low, double high, bool integral) {
        double value = ReadNumber(path, key, std::to_wstring(current).c_str(), section);
        if (!std::isfinite(value) || value < low || value > high || (integral && std::floor(value) != value))
            throw std::runtime_error("Glass setting is outside the allowed range");
        return value;
    };
    settings.maskOpacity = static_cast<float>(number(L"MaskOpacity", fallback.maskOpacity, 0, 1, false));
    settings.blurRadius = static_cast<std::uint32_t>(
        number(L"BlurRadius", fallback.blurRadius, 0, GlassSettings::MaxBlurRadius, true));
    auto& tuning = settings.tuning;
    tuning.refraction = static_cast<std::uint8_t>(number(L"Refraction", tuning.refraction, 0, 200, true));
    tuning.edgeWidth = static_cast<std::uint8_t>(number(L"EdgeWidth", tuning.edgeWidth, 1, 200, true));
    tuning.dispersion = static_cast<std::uint8_t>(number(L"Dispersion", tuning.dispersion, 0, 200, true));
    tuning.lighting = static_cast<std::uint8_t>(number(L"Lighting", tuning.lighting, 0, 200, true));
    return settings;
}

}

std::filesystem::path ExecutablePath() {
    std::wstring path(32768, L'\0');
    DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) {
        throw std::runtime_error("Cannot resolve executable path");
    }
    path.resize(length);
    return std::filesystem::path(std::move(path));
}

AppSettings LoadSettings(const std::filesystem::path& path) {
    AppSettings config;
    for (unsigned i = 0; i < CornerSettings::Keys.size(); ++i) {
        double value = ReadNumber(path, CornerSettings::Keys[i], L"8", L"Corners");
        if (!std::isfinite(value) || value < 0 || value > 48 || std::floor(value) != value)
            throw std::runtime_error("Corner radius must be a whole number between 0 and 48 DIP");
        config.corners.values[i] = static_cast<std::uint8_t>(value);
    }
    if (!config.corners.IsValid())
        throw std::runtime_error("Explorer corner radius must be 0, 4 or 8 DIP");
    // A legacy global appearance seeds each component once. Explicit component values win.
    auto legacy = ReadGlass(path, L"Glass");
    for (unsigned i = 0; i < SurfaceSettings::Keys.size(); ++i)
        config.glass.values[i] =
            ReadGlass(path, (std::wstring(L"Glass.") + SurfaceSettings::Keys[i]).c_str(), legacy);
    config.dockEnabled = ReadFeature(path, L"DockEnabled");
    // Preserve the old behavior until the new independent switch is explicitly saved.
    config.shellGlass = ReadFeature(path, L"ShellGlass");
    config.explorerGlass = ReadFeature(path, L"ExplorerGlass");
    config.contextMenuGlass = ReadFeature(path, L"ContextMenuGlass");
    config.notificationAboveTaskbar = ReadFeature(path, L"NotificationAboveTaskbar", true);
    config.dockCrystalGlass = ReadFeature(path, L"DockCrystalGlass", true);
    auto& settings = config.dock;
    settings.cornerRadius = ReadNumber(path, L"CornerRadius", L"18");
    settings.bottomDistance = Read(path, L"BottomDistance", L"").empty()
                                  ? ReadNumber(path, L"BottomGap", L"2") + ReadNumber(path, L"Lift", L"10")
                                  : ReadNumber(path, L"BottomDistance", L"12");
    settings.tintOpacity = ReadNumber(path, L"TintOpacity", L"0.35");
    settings.width = ReadNumber(path, L"Width", L"0");
    settings.height = ReadNumber(path, L"Height", L"60");
    auto adaptive = Read(path, L"AdaptiveContent", L"0");
    if (adaptive != L"0" && adaptive != L"1")
        throw std::runtime_error("Dock.AdaptiveContent must be 0 or 1");
    settings.adaptiveContent = adaptive == L"1";
    if (std::isfinite(settings.height) && settings.height >= 0)
        settings.height = std::max(settings.height, double(Settings::MinHeight));
    settings.tintColor = ReadColor(Read(path, L"TintColor", L"#202028"), "TintColor must be #RRGGBB");
    if (!settings.IsValid()) {
        throw std::runtime_error("Configuration value is outside the allowed range");
    }
    auto mode = Read(path, L"MaximizeMode", L"above");
    if (mode == L"cover")
        config.desktop.mode = window::MaximizeMode::CoverDock;
    else if (mode == L"overlay")
        config.desktop.mode = window::MaximizeMode::OverlayDock;
    else if (mode != L"above")
        throw std::runtime_error("MaximizeMode must be cover, overlay or above");
    config.desktop.gap = ReadNumber(path, L"WindowGap", L"8");
    if (!std::isfinite(config.desktop.gap) || config.desktop.gap < 0 || config.desktop.gap > 64)
        throw std::runtime_error("WindowGap must be between 0 and 64 DIP");
    return config;
}

void SaveSettings(const std::filesystem::path& path, const AppSettings& settings) {
    if (!settings.IsValid())
        throw std::runtime_error("Configuration value is outside the allowed range");
    auto target = std::filesystem::absolute(path);
    wchar_t temporary[MAX_PATH]{};
    if (!GetTempFileNameW(target.parent_path().c_str(), L"gdb", 0, temporary))
        throw std::system_error(GetLastError(), std::system_category(), "Create configuration file");
    struct Cleanup {
        const wchar_t* path;
        ~Cleanup() {
            DeleteFileW(path);
        }
    } cleanup{temporary};
    if (std::filesystem::exists(target))
        std::filesystem::copy_file(target, temporary, std::filesystem::copy_options::overwrite_existing);
    auto write = [&](const wchar_t* section, const wchar_t* key, const std::wstring& value) {
        if (!WritePrivateProfileStringW(section, key, value.c_str(), temporary))
            throw std::system_error(GetLastError(), std::system_category(), "Write configuration");
    };
    auto number = [&](const wchar_t* section, const wchar_t* key, double value) {
        wchar_t text[32]{};
        std::swprintf(text, std::size(text), L"%.9g", value);
        write(section, key, text);
    };
    auto color = [](std::uint32_t value) {
        wchar_t text[8]{};
        std::swprintf(text, std::size(text), L"#%06X", static_cast<unsigned>(value));
        return std::wstring(text);
    };
    const auto& dock = settings.dock;
    for (unsigned i = 0; i < CornerSettings::Keys.size(); ++i)
        number(L"Corners", CornerSettings::Keys[i], settings.corners.values[i]);
    number(L"Dock", L"CornerRadius", dock.cornerRadius);
    number(L"Dock", L"BottomDistance", dock.bottomDistance);
    number(L"Dock", L"Width", dock.width);
    number(L"Dock", L"Height", dock.height);
    number(L"Dock", L"AdaptiveContent", dock.adaptiveContent);
    for (const auto* retired : {L"BottomGap", L"Lift", L"Padding"})
        if (!WritePrivateProfileStringW(L"Dock", retired, nullptr, temporary))
            throw std::system_error(GetLastError(), std::system_category(), "Migrate Dock configuration");
    number(L"Dock", L"WindowGap", settings.desktop.gap);
    number(L"Dock", L"TintOpacity", dock.tintOpacity);
    write(L"Dock", L"TintColor", color(dock.tintColor));
    write(L"Dock", L"MaximizeMode",
          settings.desktop.mode == window::MaximizeMode::CoverDock     ? L"cover"
          : settings.desktop.mode == window::MaximizeMode::OverlayDock ? L"overlay"
                                                                       : L"above");
    for (unsigned i = 0; i < SurfaceSettings::Keys.size(); ++i) {
        auto section = std::wstring(L"Glass.") + SurfaceSettings::Keys[i];
        const auto& glass = settings.glass.values[i];
        write(section.c_str(), L"MaskColor",
              glass.maskColor == GlassSettings::AutoColor ? L"auto" : color(glass.maskColor));
        number(section.c_str(), L"MaskOpacity", glass.maskOpacity);
        number(section.c_str(), L"BlurRadius", glass.blurRadius);
        number(section.c_str(), L"Refraction", glass.tuning.refraction);
        number(section.c_str(), L"EdgeWidth", glass.tuning.edgeWidth);
        number(section.c_str(), L"Dispersion", glass.tuning.dispersion);
        number(section.c_str(), L"Lighting", glass.tuning.lighting);
    }
    for (const auto* key : {L"MaskColor", L"MaskOpacity", L"BlurRadius", L"Refraction", L"EdgeWidth",
                            L"Dispersion", L"Lighting"})
        if (!WritePrivateProfileStringW(L"Glass", key, nullptr, temporary))
            throw std::system_error(GetLastError(), std::system_category(), "Migrate glass configuration");
    write(L"Features", L"DockEnabled", settings.dockEnabled ? L"1" : L"0");
    if (!WritePrivateProfileStringW(L"Features", L"IconMagnification", nullptr, temporary))
        throw std::system_error(GetLastError(), std::system_category(), "Remove retired configuration");
    write(L"Features", L"ShellGlass", settings.shellGlass ? L"1" : L"0");
    write(L"Features", L"ExplorerGlass", settings.explorerGlass ? L"1" : L"0");
    write(L"Features", L"ContextMenuGlass", settings.contextMenuGlass ? L"1" : L"0");
    write(L"Features", L"NotificationAboveTaskbar", settings.notificationAboveTaskbar ? L"1" : L"0");
    write(L"Features", L"DockCrystalGlass", settings.dockCrystalGlass ? L"1" : L"0");
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, temporary);
    if (!MoveFileExW(temporary, target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        throw std::system_error(GetLastError(), std::system_category(), "Save configuration");
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, target.c_str());
}

}
