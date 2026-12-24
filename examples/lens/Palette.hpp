#pragma once

#include "Color.hpp"
#include "LensModel.hpp"
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace lens {
// The saved colors as a file other programs read: a GIMP palette for .gpl, custom properties
// for .css, and otherwise a HEX value on each line.
[[nodiscard]] std::string write_palette(std::span<const SwatchEntry>, const std::filesystem::path& target);
// The lines Lens keeps between runs, newest first. Bad lines are skipped.
[[nodiscard]] std::string write_history(std::span<const SwatchEntry>);
[[nodiscard]] std::vector<SwatchEntry> read_history(std::string_view);
// #abc, #aabbcc, aabbcc.
[[nodiscard]] std::optional<RgbColor> parse_hex(std::string_view) noexcept;

[[nodiscard]] bool write_file(const std::filesystem::path&, std::string_view bytes) noexcept;
[[nodiscard]] std::string read_file(const std::filesystem::path&);
// Encodes BGRA rows without their alpha, which a captured picture does not mean. Throws on failure.
void write_png(const std::filesystem::path&, IntSize, std::span<const std::uint8_t> pixels, std::uint32_t stride);
}
