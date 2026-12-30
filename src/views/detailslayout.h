// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <algorithm>
#include <cmath>

namespace fm::detailslayout {

inline constexpr double kMargin = 18;
inline constexpr double kColumnGap = 10;

struct Columns
{
    bool stacked;
    double caption;
    double value;
};

// Match the Finder-style two-column layout when there is room. Long
// translations, large fonts and narrow windows fall back to stacked rows.
inline Columns columns(double innerWidth, double widestCaption, double fontSize)
{
    const double inner = std::max(1.0, innerWidth);
    const double minimumValue = std::max(94.0, fontSize * 8);
    const double caption = std::max(64.0, std::ceil(widestCaption));
    if (inner < 210 || caption > inner * 0.48 || inner - caption - kColumnGap < minimumValue)
        return {true, inner, inner};
    return {false, caption, inner - caption - kColumnGap};
}

inline double previewHeight(double innerWidth, bool image, double aspectRatio)
{
    if (!image)
        return 116;
    const double ratio = std::clamp(aspectRatio, 0.5, 3.0);
    return std::clamp(innerWidth / ratio, 100.0, 280.0);
}

} // namespace fm::detailslayout
