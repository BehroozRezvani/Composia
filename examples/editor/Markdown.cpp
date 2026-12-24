#include "Markdown.hpp"
#include "Text.hpp"
#include <algorithm>
#include <cwctype>
#include <format>
#include <optional>

namespace editor {
namespace {
// How far to look for the end of a span. A line of nothing but asterisks stays cheap.
constexpr std::size_t reach = 2000;

bool space(wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r'; }
bool punctuation(wchar_t c) { return c < 128 && std::iswpunct(c); }

std::size_t closing(std::wstring_view text, std::size_t from, std::wstring_view mark) {
    const auto end = std::min(text.size(), from + reach);
    for (auto at = from; at + mark.size() <= end; ++at) {
        if (text[at] == L'\\') { ++at; continue; }
        if (!text.substr(at).starts_with(mark) || at == from || space(text[at - 1])) { continue; }
        // In a run of three, the single mark opened last closes first.
        if (mark.size() == 2 && at + 2 < text.size() && text[at + 2] == mark[0]) { continue; }
        // A single mark is not half of a double one.
        if (mark.size() == 1 && at + 1 < text.size() && text[at + 1] == mark[0]) { ++at; continue; }
        if (mark[0] == L'_' && at + mark.size() < text.size() && std::iswalnum(text[at + mark.size()])) { continue; }
        return at;
    }
    return text.npos;
}

void append(Inline& out, std::wstring_view text, unsigned style, const std::wstring& link) {
    if (text.empty()) { return; }
    if (style || !link.empty()) {
        if (!out.spans.empty() && out.spans.back().start + out.spans.back().length == out.text.size() &&
            out.spans.back().style == style && out.spans.back().link == link) { out.spans.back().length += text.size(); }
        else { out.spans.push_back({out.text.size(), text.size(), style, link}); }
    }
    out.text += text;
}

void inline_text(Inline& out, std::wstring_view text, unsigned style, const std::wstring& link) {
    for (std::size_t i = 0; i < text.size();) {
        const auto rest = text.substr(i);
        const wchar_t c = text[i];
        if (c == L'\\' && i + 1 < text.size() && punctuation(text[i + 1])) { append(out, text.substr(i + 1, 1), style, link); i += 2; continue; }
        if (c == L'`') {
            if (const auto end = text.substr(0, std::min(text.size(), i + reach)).find(L'`', i + 1); end != text.npos && end > i + 1) {
                append(out, text.substr(i + 1, end - i - 1), style | Inline::code, link);
                i = end + 1;
                continue;
            }
        }
        // More than three marks together open nothing.
        const auto run = c == L'*' || c == L'_' || c == L'~' ? std::min(rest.find_first_not_of(c), rest.size()) : 0;
        if (run > 3) {
            append(out, rest.substr(0, run), style, link);
            i += run;
            continue;
        }
        const bool opens = i == 0 || !std::iswalnum(text[i - 1]);
        bool styled{};
        for (const auto& [mark, adds] : {std::pair<std::wstring_view, unsigned>{L"**", Inline::bold}, {L"__", Inline::bold}, {L"~~", Inline::struck},
                 {L"*", Inline::italic}, {L"_", Inline::italic}}) {
            if (!rest.starts_with(mark) || rest.size() <= mark.size() || space(rest[mark.size()]) || (mark[0] == L'_' && !opens) ||
                (mark.size() == 1 && rest[1] == mark[0])) { continue; }
            const auto end = closing(text, i + mark.size(), mark);
            if (end == text.npos) { continue; }
            inline_text(out, text.substr(i + mark.size(), end - i - mark.size()), style | adds, link);
            i = end + mark.size();
            styled = true;
            break;
        }
        if (styled) { continue; }
        if (c == L'[' && link.empty()) {
            const auto window = text.substr(0, std::min(text.size(), i + reach));
            const auto middle = window.find(L"](", i + 1), end = middle == window.npos ? window.npos : window.find(L')', middle + 2);
            if (end != window.npos && window.substr(i, middle - i).find(L'\r') == window.npos) {
                auto target = std::wstring{window.substr(middle + 2, end - middle - 2)};
                target = target.substr(0, target.find(L' '));   // A title may follow the address.
                inline_text(out, window.substr(i + 1, middle - i - 1), style, target.empty() ? std::wstring{L"#"} : target);
                i = end + 1;
                continue;
            }
        }
        if (link.empty() && opens && (rest.starts_with(L"https://") || rest.starts_with(L"http://"))) {
            auto end = std::min(rest.find_first_of(L" \t\r<>\"|"), rest.size());
            while (end && std::wstring_view{L".,;:!?)"}.find(rest[end - 1]) != std::wstring_view::npos) { --end; }
            append(out, rest.substr(0, end), style, std::wstring{rest.substr(0, end)});
            i += end;
            continue;
        }
        append(out, text.substr(i, 1), style, link);
        ++i;
    }
}

struct Item { std::size_t indent{}, prefix{}; std::wstring marker; };
// The bullet or number that starts a line, if there is one.
std::optional<Item> list_item(std::wstring_view line) {
    Item item;
    std::size_t at{};
    for (; at < line.size() && (line[at] == L' ' || line[at] == L'\t'); ++at) { item.indent += line[at] == L'\t' ? 4 : 1; }
    auto end = at;
    if (at < line.size() && std::wstring_view{L"-*+"}.find(line[at]) != std::wstring_view::npos) { ++end; item.marker = L"\u2022"; }
    else {
        while (end < line.size() && end < at + 9 && line[end] >= L'0' && line[end] <= L'9') { ++end; }
        if (end == at || end == line.size() || (line[end] != L'.' && line[end] != L')')) { return {}; }
        item.marker = std::wstring{line.substr(at, end - at)} + L".";
        ++end;
    }
    if (end >= line.size() || line[end] != L' ') { return {}; }
    item.prefix = end + 1;
    return item;
}

int heading(std::wstring_view line) {
    const auto level = std::min(line.find_first_not_of(L'#'), line.size());
    return level >= 1 && level <= 6 && level < line.size() && line[level] == L' ' ? static_cast<int>(level) : 0;
}
bool rule(std::wstring_view line) {
    std::size_t marks{};
    const wchar_t mark = line.empty() ? L' ' : line[line.find_first_not_of(L' ') == line.npos ? 0 : line.find_first_not_of(L' ')];
    for (const wchar_t c : line) { if (c == mark) { ++marks; } else if (c != L' ') { return false; } }
    return marks >= 3 && (mark == L'-' || mark == L'*' || mark == L'_');
}
std::vector<std::wstring_view> cells(std::wstring_view line) {
    std::vector<std::wstring_view> found;
    const auto trim = [](std::wstring_view s) {
        while (!s.empty() && space(s.front())) { s.remove_prefix(1); }
        while (!s.empty() && space(s.back())) { s.remove_suffix(1); }
        return s;
    };
    line = trim(line);
    if (line.starts_with(L'|')) { line.remove_prefix(1); }
    for (std::size_t from = 0;;) {
        auto end = line.find(L'|', from);
        while (end != line.npos && end && line[end - 1] == L'\\') { end = line.find(L'|', end + 1); }
        const auto cell = trim(line.substr(from, end == line.npos ? end : end - from));
        if (end == line.npos) { if (!cell.empty()) { found.push_back(cell); } break; }
        found.push_back(cell);
        from = end + 1;
    }
    return found;
}
bool divider(std::wstring_view line) {
    if (line.find(L'|') == line.npos || line.find(L'-') == line.npos) { return false; }
    return line.find_first_not_of(L"|-: \t") == line.npos;
}
}

Inline parse_inline(std::wstring_view text) {
    Inline out;
    inline_text(out, text, 0, {});
    return out;
}

std::vector<Block> parse_markdown(std::wstring_view text) {
    std::vector<std::wstring_view> lines;
    for (std::size_t from = 0; from <= text.size();) {
        const auto end = std::min(text.find(L'\r', from), text.size());
        lines.push_back(text.substr(from, end - from));
        from = end + 1;
    }
    std::vector<Block> blocks;
    std::vector<std::size_t> indents;   // Of the open list, outermost first.
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const auto line = lines[i];
        if (line.find_first_not_of(L" \t") == line.npos) { continue; }
        if (line.starts_with(L"```")) {
            Block block{Block::Kind::code};
            for (++i; i < lines.size() && !lines[i].starts_with(L"```"); ++i) { (block.content.text += lines[i]) += L'\n'; }
            if (!block.content.text.empty()) { block.content.text.pop_back(); }
            blocks.push_back(std::move(block));
            indents.clear();
            continue;
        }
        if (const int level = heading(line)) {
            blocks.push_back({Block::Kind::heading, level, {}, parse_inline(line.substr(static_cast<std::size_t>(level) + 1))});
            indents.clear();
            continue;
        }
        if (rule(line)) { blocks.push_back({Block::Kind::rule}); indents.clear(); continue; }
        if (auto item = list_item(line)) {
            while (!indents.empty() && item->indent < indents.back()) { indents.pop_back(); }
            if (indents.empty() || item->indent > indents.back() + 1) { indents.push_back(item->indent); }
            auto content = line.substr(item->prefix);
            if (content.starts_with(L"[ ] ")) { item->marker = L"\u2610"; content.remove_prefix(4); }
            else if (content.starts_with(L"[x] ") || content.starts_with(L"[X] ")) { item->marker = L"\u2611"; content.remove_prefix(4); }
            blocks.push_back({Block::Kind::item, static_cast<int>(indents.size()) - 1, std::move(item->marker), parse_inline(content)});
            continue;
        }
        if (line.starts_with(L">")) {
            std::wstring quote;
            for (; i < lines.size() && lines[i].starts_with(L">"); ++i) {
                auto part = lines[i].substr(1);
                if (part.starts_with(L' ')) { part.remove_prefix(1); }
                (quote += part) += L'\n';
            }
            --i;
            quote.pop_back();
            blocks.push_back({Block::Kind::quote, 0, {}, parse_inline(quote)});
            indents.clear();
            continue;
        }
        if (line.find(L'|') != line.npos && i + 1 < lines.size() && divider(lines[i + 1])) {
            Block table{Block::Kind::table};
            const auto columns = cells(line).size();
            for (auto row = i; row < lines.size() && lines[row].find(L'|') != line.npos; ++row) {
                if (row == i + 1) { continue; }
                auto& parsed = table.rows.emplace_back();
                for (const auto cell : cells(lines[row])) { if (parsed.size() < columns) { parsed.push_back(parse_inline(cell)); } }
                parsed.resize(columns);
            }
            i += table.rows.size();   // The rows and the divider, less the step of the loop.
            blocks.push_back(std::move(table));
            indents.clear();
            continue;
        }
        // Text keeps its line breaks, as Notepad shows it.
        std::wstring paragraph{line};
        while (i + 1 < lines.size() && lines[i + 1].find_first_not_of(L" \t") != line.npos && !heading(lines[i + 1]) && !list_item(lines[i + 1]) &&
               !rule(lines[i + 1]) && !lines[i + 1].starts_with(L">") && !lines[i + 1].starts_with(L"```")) { (paragraph += L'\n') += lines[++i]; }
        blocks.push_back({Block::Kind::paragraph, 0, {}, parse_inline(paragraph)});
        indents.clear();
    }
    return blocks;
}

bool is_markdown(std::wstring_view name) noexcept {
    const auto ends = [&](std::wstring_view with) {
        return name.size() > with.size() && CompareStringOrdinal(name.data() + name.size() - with.size(), static_cast<int>(with.size()),
            with.data(), static_cast<int>(with.size()), TRUE) == CSTR_EQUAL;
    };
    return ends(L".md") || ends(L".markdown");
}

namespace {
void wrap(composia::TextBox& box, std::wstring_view mark) {
    auto s = box.selection();
    const auto length = static_cast<long>(length_of(box)), m = static_cast<long>(mark.size());
    if (s.start == s.end) {
        // The word at the caret. Between words, the marks wait for text.
        while (s.start > 0 && std::iswalnum(text_range(box, s.start - 1, s.start).front())) { --s.start; }
        while (s.end < length && std::iswalnum(text_range(box, s.end, s.end + 1).front())) { ++s.end; }
    }
    auto text = text_range(box, s.start, s.end);
    // Marks belong next to letters, not next to the spaces a double click selects.
    while (!text.empty() && space(text.back())) { text.pop_back(); --s.end; }
    while (!text.empty() && space(text.front())) { text.erase(0, 1); ++s.start; }
    if (text.find(L'\r') != text.npos) { return; }   // A span cannot cross paragraphs.
    const auto before = text_range(box, std::max(0L, s.start - 3), s.start), after = text_range(box, s.end, std::min(length, s.end + 3));
    // For a single *, a pair on either side is bold, not italic. Three are both.
    const auto run = [&](const std::wstring& near_text, bool back) {
        long count{};
        for (; count < static_cast<long>(near_text.size()); ++count) {
            if (near_text[static_cast<std::size_t>(back ? static_cast<long>(near_text.size()) - 1 - count : count)] != mark[0]) { break; }
        }
        return count;
    };
    const auto has = [&](long count) { return m == 1 && mark[0] == L'*' ? count % 2 == 1 : count >= m; };
    if (has(run(before, true)) && has(run(after, false))) {
        box.select(s.start - m, s.end + m);
        box.replace_selection(text);
        box.select(s.start - m, s.end - m);
        return;
    }
    if (static_cast<long>(text.size()) > 2 * m && text.starts_with(mark) && text.ends_with(mark) && has(run(text.substr(0, 3), false))) {
        box.select(s.start, s.end);
        box.replace_selection(std::wstring_view{text}.substr(mark.size(), text.size() - 2 * mark.size()));
        box.select(s.start, s.end - 2 * m);
        return;
    }
    box.select(s.start, s.end);
    box.replace_selection(std::wstring{mark} + text + std::wstring{mark});
    box.select(s.start + m, s.end + m);
}

// Without the mark of a heading or a list.
std::wstring_view bare(std::wstring_view line) {
    if (const int level = heading(line)) { return line.substr(static_cast<std::size_t>(level) + 1); }
    if (const auto item = list_item(line)) { return line.substr(item->prefix); }
    return line;
}

std::wstring plain(std::wstring_view line) { return parse_inline(bare(line)).text; }

void each_line(composia::TextBox& box, Format format) {
    const auto s = box.selection();
    long start{}, end{};
    auto range = text_object(box, s.start);
    THROW_IF_FAILED(range->StartOf(tomParagraph, tomMove, nullptr));
    THROW_IF_FAILED(range->GetStart(&start));
    range = text_object(box, s.end > s.start ? s.end - 1 : s.end);
    THROW_IF_FAILED(range->Expand(tomParagraph, nullptr));
    THROW_IF_FAILED(range->GetEnd(&end));
    end = std::min(end, static_cast<long>(length_of(box)));
    auto text = text_range(box, start, end);
    const bool last = text.ends_with(L'\r');
    if (last) { text.pop_back(); --end; }
    std::vector<std::wstring_view> lines;
    for (std::size_t from = 0; from <= text.size();) {
        const auto stop = std::min(text.find(L'\r', from), text.size());
        lines.push_back(std::wstring_view{text}.substr(from, stop - from));
        from = stop + 1;
    }
    const auto level = format == Format::heading1 ? 1 : format == Format::heading2 ? 2 : format == Format::heading3 ? 3 : 0;
    const auto marked = [&](std::wstring_view line) {
        if (level) { return heading(line) == level; }
        const auto item = list_item(line);
        return item && (item->marker == L"\u2022") == (format == Format::bullets);
    };
    const bool off = (level || format == Format::bullets || format == Format::numbers) && std::ranges::all_of(lines, marked);
    std::wstring result;
    int number{};
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i) { result += L'\r'; }
        if (format == Format::clear) { result += plain(lines[i]); continue; }
        if (!off && level) { result += std::wstring(static_cast<std::size_t>(level), L'#') + L' '; }
        if (!off && format == Format::bullets) { result += L"- "; }
        if (!off && format == Format::numbers) { result += std::format(L"{}. ", ++number); }
        result += bare(lines[i]);
    }
    if (result == text) { return; }
    box.select(start, end);
    box.replace_selection(result);
    const auto stop = start + static_cast<long>(result.size());
    if (s.start == s.end) { box.select(stop, stop); } else { box.select(start, stop); }
}
}

void apply_format(composia::TextBox& box, Format format) {
    if (box.options().readOnly) { return; }
    switch (format) {
    case Format::bold: wrap(box, L"**"); break;
    case Format::italic: wrap(box, L"*"); break;
    case Format::struck: wrap(box, L"~~"); break;
    case Format::link: {
        const auto s = box.selection();
        auto text = text_range(box, s.start, s.end);
        if (text.find(L'\r') != text.npos) { return; }
        if (text.empty()) { text = L"text"; }
        const auto address = parse_inline(text);
        const bool web = address.spans.size() == 1 && address.spans[0].link == text;
        box.replace_selection(web ? L"[text](" + text + L")" : L"[" + text + L"](https://)");
        // Select what is left to fill in.
        const auto from = s.start + (web ? 1 : static_cast<long>(text.size()) + 3);
        box.select(from, from + (web ? 4 : 8));
        break;
    }
    case Format::table: {
        const auto at = box.selection().end;
        const bool fresh = at == 0 || text_range(box, at - 1, at) == L"\r";
        box.select(at, at);
        box.replace_selection(std::wstring{fresh ? L"" : L"\r"} + L"| Column 1 | Column 2 |\r| --- | --- |\r|  |  |\r");
        const auto from = at + (fresh ? 2 : 3);
        box.select(from, from + 8);
        break;
    }
    default: each_line(box, format); break;
    }
}
}
