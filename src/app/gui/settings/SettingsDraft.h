#pragma once
#include "AppSettings.h"
#include <map>
#include <optional>
#include <stdexcept>
#include <string>

namespace glass::gui {
enum class Setting {
    DockCorner,
    BottomDistance,
    DockWidth,
    DockHeight,
    WindowGap,
    TintOpacity,
    Blur,
    Refraction,
    EdgeWidth,
    Dispersion,
    Lighting,
    MaskOpacity,
    TintColor,
    MaskColor,
    AutoColor,
    DockEnabled,
    ShellEnabled,
    ExplorerEnabled,
    MenuEnabled,
    AdaptiveContent,
    DockCrystalGlass,
    Maximize,
    NotificationAboveTaskbar,
    TrayCorner,
    StartCorner,
    QuickCorner,
    NotificationCorner,
    ExplorerCorner,
    MenuCorner
};
enum class FieldKind { Number, Color, Toggle, Choice };
struct SettingSpec {
    Setting field;
    const wchar_t* title;
    FieldKind kind;
    double minimum, maximum;
    bool integral, material;
    double (*read)(const AppSettings&, GlassComponent);
    void (*write)(AppSettings&, GlassComponent, double);
    double scale = 1;
};
const SettingSpec& Spec(Setting field);
std::optional<double> ParseNumber(std::wstring_view text);

class SettingError : public std::runtime_error {
public:
    SettingError(Setting field, const std::string& message) : std::runtime_error(message), field(field) {}
    Setting field;
};

class SettingsDraft {
public:
    void Replace(const AppSettings& settings);
    void MarkSaved();
    bool Dirty() const;
    bool Set(Setting field, std::wstring_view text);
    void Set(Setting field, double value);
    bool Normalize(Setting field);
    std::wstring Text(Setting field) const;
    double Number(Setting field) const;
    const AppSettings& Value() const {
        return m_value;
    }
    const AppSettings& Read() const;
    void Select(GlassComponent component);
    GlassComponent Component() const {
        return m_component;
    }
    void WidthLimit(double maximum);

private:
    double Maximum(const SettingSpec& spec) const;
    AppSettings m_value, m_saved;
    GlassComponent m_component = GlassComponent::Dock;
    std::map<Setting, std::wstring> m_invalid;
    std::array<std::uint32_t, static_cast<unsigned>(GlassComponent::Count)> m_colors = [] {
        std::array<std::uint32_t, static_cast<unsigned>(GlassComponent::Count)> colors;
        colors.fill(0xFFFFFF);
        return colors;
    }();
    double m_widthLimit = Settings::MaxWidth;
};
} // namespace glass::gui
