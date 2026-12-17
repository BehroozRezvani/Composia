#include "Color.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace lens {
namespace {

double linearize_channel(std::uint8_t value) noexcept {
    const double c = static_cast<double>(value) / 255.0;
    return c <= 0.04045 ? (c / 12.92) : std::pow((c + 0.055) / 1.055, 2.4);
}

} // namespace

int RgbDelta::max_abs() const noexcept {
    return std::max({std::abs(dr), std::abs(dg), std::abs(db)});
}

HslColor rgb_to_hsl(RgbColor color) noexcept {
    const double r = static_cast<double>(color.r) / 255.0;
    const double g = static_cast<double>(color.g) / 255.0;
    const double b = static_cast<double>(color.b) / 255.0;

    const double maxChannel = std::max({r, g, b});
    const double minChannel = std::min({r, g, b});
    const double delta = maxChannel - minChannel;
    const double lightness = (maxChannel + minChannel) * 0.5;

    double hue = 0.0;
    double saturation = 0.0;
    if (delta > 1e-9) {
        saturation = delta / (1.0 - std::abs(2.0 * lightness - 1.0));
        if (maxChannel == r) {
            hue = 60.0 * std::fmod((g - b) / delta, 6.0);
        } else if (maxChannel == g) {
            hue = 60.0 * (((b - r) / delta) + 2.0);
        } else {
            hue = 60.0 * (((r - g) / delta) + 4.0);
        }
        if (hue < 0.0) {
            hue += 360.0;
        }
    }

    int h = static_cast<int>(std::lround(hue)) % 360;
    if (h < 0) {
        h += 360;
    }
    const int s = std::clamp(static_cast<int>(std::lround(saturation * 100.0)), 0, 100);
    const int l = std::clamp(static_cast<int>(std::lround(lightness * 100.0)), 0, 100);
    return {h, s, l};
}

double relative_luminance(RgbColor color) noexcept {
    return 0.2126 * linearize_channel(color.r) + 0.7152 * linearize_channel(color.g) + 0.0722 * linearize_channel(color.b);
}

double contrast_ratio(RgbColor a, RgbColor b) noexcept {
    const double la = relative_luminance(a);
    const double lb = relative_luminance(b);
    const double lighter = std::max(la, lb);
    const double darker = std::min(la, lb);
    return (lighter + 0.05) / (darker + 0.05);
}

bool prefers_dark_ink(RgbColor background) noexcept {
    const double vsWhite = contrast_ratio(background, {255, 255, 255, 255});
    const double vsBlack = contrast_ratio(background, {0, 0, 0, 255});
    return vsBlack >= vsWhite;
}

RgbDelta color_delta(RgbColor a, RgbColor b) noexcept {
    return {
        static_cast<int>(b.r) - static_cast<int>(a.r),
        static_cast<int>(b.g) - static_cast<int>(a.g),
        static_cast<int>(b.b) - static_cast<int>(a.b),
    };
}

std::wstring format_hex(RgbColor color) {
    return std::format(L"#{:02X}{:02X}{:02X}", color.r, color.g, color.b);
}

std::wstring format_rgb(RgbColor color) {
    return std::format(L"rgb({}, {}, {})", color.r, color.g, color.b);
}

std::wstring format_hsl(RgbColor color) {
    const auto hsl = rgb_to_hsl(color);
    return std::format(L"hsl({}, {}%, {}%)", hsl.h, hsl.s, hsl.l);
}

std::wstring format_color(RgbColor color, ColorFormat format) {
    switch (format) {
    case ColorFormat::hex: return format_hex(color);
    case ColorFormat::rgb: return format_rgb(color);
    case ColorFormat::hsl: return format_hsl(color);
    }
    return format_hex(color);
}

std::wstring format_delta(RgbColor a, RgbColor b) {
    const auto d = color_delta(a, b);
    if (d.identical()) {
        return L"Identical (Δ0)";
    }
    return std::format(L"ΔR {:+d}  ΔG {:+d}  ΔB {:+d}", d.dr, d.dg, d.db);
}

} // namespace lens
