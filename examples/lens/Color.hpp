#pragma once

#include <cstdint>
#include <string>

namespace lens {

struct RgbColor {
    std::uint8_t r{};
    std::uint8_t g{};
    std::uint8_t b{};
    std::uint8_t a{255};

    [[nodiscard]] constexpr std::uint32_t to_rgb24() const noexcept {
        return (static_cast<std::uint32_t>(r) << 16) | (static_cast<std::uint32_t>(g) << 8) | static_cast<std::uint32_t>(b);
    }

    [[nodiscard]] static constexpr RgbColor from_bgra(std::uint8_t b, std::uint8_t g, std::uint8_t r, std::uint8_t a = 255) noexcept {
        return {r, g, b, a};
    }

    bool operator==(const RgbColor&) const = default;
};

struct HslColor {
    int h{}; // 0..359 degrees
    int s{}; // 0..100 percent
    int l{}; // 0..100 percent

    bool operator==(const HslColor&) const = default;
};

struct RgbDelta {
    int dr{};
    int dg{};
    int db{};

    [[nodiscard]] int max_abs() const noexcept;
    [[nodiscard]] bool identical() const noexcept { return dr == 0 && dg == 0 && db == 0; }

    bool operator==(const RgbDelta&) const = default;
};

enum class ColorFormat { hex, rgb, hsl };

[[nodiscard]] HslColor rgb_to_hsl(RgbColor color) noexcept;
[[nodiscard]] double relative_luminance(RgbColor color) noexcept;
[[nodiscard]] double contrast_ratio(RgbColor a, RgbColor b) noexcept;
[[nodiscard]] bool prefers_dark_ink(RgbColor background) noexcept;
[[nodiscard]] RgbDelta color_delta(RgbColor a, RgbColor b) noexcept;

[[nodiscard]] std::wstring format_hex(RgbColor color);
[[nodiscard]] std::wstring format_rgb(RgbColor color);
[[nodiscard]] std::wstring format_hsl(RgbColor color);
[[nodiscard]] std::wstring format_color(RgbColor color, ColorFormat format);
[[nodiscard]] std::wstring format_delta(RgbColor a, RgbColor b);

} // namespace lens
