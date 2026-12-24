#pragma once

#include <composia/TextBox.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

// Markdown as the formatted view shows it: headings, nested lists and tasks, quotes, code,
// tables, rules, and bold, italic, struck, code and linked text inside them.
struct Inline {
    enum Style : unsigned { bold = 1, italic = 2, struck = 4, code = 8 };
    struct Span {
        std::size_t start{}, length{};
        unsigned style{};
        std::wstring link{};
        bool operator==(const Span&) const = default;
    };
    std::wstring text;
    std::vector<Span> spans;   // Plain text has none.
};
struct Block {
    enum class Kind { paragraph, heading, item, quote, code, rule, table };
    Kind kind{};
    int level{};               // A heading's 1 to 6, or a list item's depth from 0.
    std::wstring marker{};     // An item's bullet, number or check box.
    Inline content{};
    std::vector<std::vector<Inline>> rows{};   // A table's, the header first.
};
[[nodiscard]] std::vector<Block> parse_markdown(std::wstring_view text);
[[nodiscard]] Inline parse_inline(std::wstring_view text);
[[nodiscard]] bool is_markdown(std::wstring_view fileName) noexcept;

// The toolbar's commands. Each is one undo step on the selection, or the word or line at the
// caret, and a second use takes the formatting away again.
enum class Format { body, heading1, heading2, heading3, bullets, numbers, bold, italic, struck, link, table, clear };
void apply_format(composia::TextBox&, Format);
}
