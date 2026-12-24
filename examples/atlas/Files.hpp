#pragma once

#include <windows.h>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace atlas {

// Replaces a file in one step. False leaves the old one.
[[nodiscard]] bool write_file(const std::filesystem::path&, std::string_view bytes) noexcept;
[[nodiscard]] std::string read_file(const std::filesystem::path&, std::size_t largest = 32 << 20);   // Empty for a missing or huge file.

// What the program brings along, by its number in Earth.rc.
[[nodiscard]] std::span<const unsigned char> resource(int id);
// Compressed with Windows' own algorithm. Damaged bytes come back empty.
[[nodiscard]] std::vector<unsigned char> pack(std::span<const unsigned char>);
[[nodiscard]] std::vector<unsigned char> unpack(std::span<const unsigned char>);
// SHA-256, in small letters.
[[nodiscard]] std::string hash(std::span<const unsigned char>);

[[nodiscard]] std::string narrow(std::wstring_view);   // To UTF-8, and back.
[[nodiscard]] std::wstring widen(std::string_view);
}
