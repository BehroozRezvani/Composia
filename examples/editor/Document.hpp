#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace editor {
inline constexpr unsigned documentLimit = 16 * 1024 * 1024;

struct Document {
    std::wstring text;
    std::wstring newline{L"\r\n"};
    bool bom{};
};

struct DocumentStats {
    std::size_t lines{1};
    std::size_t words{};
    std::size_t characters{};
};

Document read_document(const std::filesystem::path&);
void write_document(const std::filesystem::path&, std::wstring_view text, std::wstring_view newline, bool bom);
[[nodiscard]] DocumentStats count_stats(std::wstring_view text) noexcept;
[[nodiscard]] std::wstring_view newline_label(std::wstring_view newline) noexcept;
}
