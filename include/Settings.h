#pragma once

#include <cmath>
#include <cstdint>

namespace glass {

struct Settings {
    static constexpr int MinHeight = 44, MaxHeight = 160, MaxBottomDistance = 160, MaxWidth = 32768;
    double cornerRadius = 18;
    double bottomDistance = 12;
    double tintOpacity = 0.35;
    double width = 0;
    double height = 48;
    std::uint32_t tintColor = 0x202028;
    std::uint32_t adaptiveContent = 0;

    bool operator==(const Settings&) const = default;
    bool IsValid() const {
        return std::isfinite(cornerRadius) && cornerRadius >= 0 && cornerRadius <= 48 &&
               std::isfinite(bottomDistance) && bottomDistance >= 0 && bottomDistance <= MaxBottomDistance &&
               std::isfinite(tintOpacity) && tintOpacity >= 0 && tintOpacity <= 1 && std::isfinite(width) &&
               width >= 0 && width <= MaxWidth && std::isfinite(height) && height >= MinHeight &&
               height <= MaxHeight && tintColor <= 0xFFFFFF && adaptiveContent <= 1;
    }
};

} // namespace glass
