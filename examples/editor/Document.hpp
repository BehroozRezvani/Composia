#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace editor {
inline constexpr std::size_t documentLimit = 16 * 1024 * 1024; // Bytes in a file.

enum class Encoding { ansi, utf16_le, utf16_be, utf8, utf8_bom };
enum class LineEnding { crlf, lf, cr };

// Text uses one carriage return per paragraph, as Rich Edit does. The file's own
// encoding and line endings come back when it is written.
struct Document {
    std::wstring text;
    Encoding encoding{Encoding::utf8};
    LineEnding ending{LineEnding::crlf};
};

// A byte order mark decides the encoding. Without one, valid UTF-8 wins, then UTF-16 with
// a clear pattern of zero bytes, then the system's ANSI code page.
[[nodiscard]] Encoding detect_encoding(std::string_view bytes) noexcept;
// Throws std::runtime_error for text the encoding cannot represent or Rich Edit cannot hold.
[[nodiscard]] Document decode(std::string_view bytes, std::optional<Encoding> encoding = {});
[[nodiscard]] std::string encode(std::wstring_view text, Encoding, LineEnding);
// False when saving would replace characters, which only ANSI does.
[[nodiscard]] bool representable(std::wstring_view text, Encoding);

[[nodiscard]] Document read_document(const std::filesystem::path&, std::optional<Encoding> encoding = {});
// Flushes a temporary file beside the target, then replaces it.
void write_file(const std::filesystem::path&, std::string_view bytes);
void write_document(const std::filesystem::path&, const Document&);

struct DocumentStats {
    std::size_t lines{1};
    std::size_t words{};
    std::size_t characters{};
};
[[nodiscard]] DocumentStats count_stats(std::wstring_view text) noexcept;

[[nodiscard]] std::wstring_view label(Encoding) noexcept;
[[nodiscard]] std::wstring_view label(LineEnding) noexcept;
}
