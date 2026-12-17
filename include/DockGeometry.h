#pragma once
#include "Settings.h"
#include <algorithm>

namespace glass {

inline constexpr double DockVerticalInset = 6;
inline constexpr double DockHorizontalInset = 12;
inline constexpr double DockSectionGap = 26;

// DIP dimensions. Fit uniformly inside fixed insets; the section gap never scales.
struct DockGeometry {
    double width, height, contentLeft, contentTop, bottomDistance;
    double contentScale = 1;
};

inline DockGeometry ResolveDockGeometry(const Settings& settings, double contentWidth, double contentHeight,
                                        double availableWidth, double sectionGap = 0) {
    double height = std::max(settings.height, double(Settings::MinHeight));
    double verticalInset = std::clamp((height - contentHeight) / 2.0, 0.0, DockVerticalInset);
    double scale = 1;
    double elementsWidth = std::max(0.0, contentWidth - sectionGap);
    if (settings.adaptiveContent && elementsWidth > 0 && contentHeight > 0) {
        double limit =
            settings.width > 0
                ? std::min(availableWidth, std::max(settings.width, contentWidth + 2 * DockHorizontalInset))
                : availableWidth;
        scale = std::max(1.0, std::min((height - 2 * verticalInset) / contentHeight,
                                       (limit - 2 * DockHorizontalInset - sectionGap) / elementsWidth));
    }
    contentWidth = elementsWidth * scale + sectionGap;
    contentHeight *= scale;
    double width = std::min(availableWidth, std::max(settings.width, contentWidth + 2 * DockHorizontalInset));
    return {width, height, (width - contentWidth) / 2, (height - contentHeight) / 2, settings.bottomDistance,
            scale};
}

}
