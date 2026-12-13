#include "TextBoxHost.hpp"
#include <composia/TextLayout.hpp>
#include <algorithm>
#include <cmath>
#include <tom.h>
#include <usp10.h>

namespace composia {
namespace {
// These marks affect visual order but have no highlight of their own.
bool invisible(wchar_t c) {
    return c == 0x061c || (c >= 0x200b && c <= 0x200f) || (c >= 0x202a && c <= 0x202e) ||
           (c >= 0x2066 && c <= 0x2069) || c == 0xfeff;
}

// Rich Edit's range bounds can span unselected letters between two visual runs.
// Order the runs first, then ask Rich Edit for just the edges of each highlight.
struct VisualLine {
    VisualLine(const TextBox::Options& options, IDWriteFactory7* factory) : style(options), fonts(factory), items(32) {}
    const TextBox::Options& style;
    IDWriteFactory7* fonts;
    float space{};
    std::vector<SCRIPT_ITEM> items;
    std::vector<BYTE> levels;
    std::vector<int> order;

    float space_width() {
        if (!space) {
            TextLayout layout{fonts, L" ", style.fontSize, DWRITE_FONT_WEIGHT_NORMAL, style.fontFamily};
            space = std::round(layout.metrics().widthIncludingTrailingWhitespace);
        }
        return space;
    }

    void arrange(const wchar_t* text, int length, int lineLength) {
        SCRIPT_CONTROL control{};
        SCRIPT_STATE state{};
        int count{};
        const auto limit = size_t(length) + 2;
        for (;;) {
            const auto hr = ScriptItemize(text, length, static_cast<int>(items.size() - 1), &control, &state,
                                          items.data(), &count);
            if (hr != E_OUTOFMEMORY || items.size() >= limit) {
                THROW_IF_FAILED(hr);
                break;
            }
            items.resize(std::min(limit, items.size() * 2));
        }
        while (count > 1 && items[count - 1].iCharPos >= lineLength) { --count; }
        levels.resize(count);
        order.resize(count);
        for (int i = 0; i < count; ++i) { levels[i] = static_cast<BYTE>(items[i].a.s.uBidiLevel); }
        THROW_IF_FAILED(ScriptLayout(count, levels.data(), order.data(), nullptr));
    }

    static float coordinate(ITextRange2& range, const wchar_t* text, LONG begin, LONG pos, LONG edge) {
        if (pos > 0 && IS_SURROGATE_PAIR(text[pos - 1], text[pos])) { --pos; }
        // tomEnd can belong to the next run, on the other side of the line.
        THROW_IF_FAILED(range.SetRange(begin + pos + 1, begin + pos));
        LONG x{}, y{};
        THROW_IF_FAILED(range.GetPoint(tomClientCoord | tomStart | tomAllowOffClient | edge, &x, &y));
        return float(x);
    }

    template <class Emit>
    void spans(ITextRange2& range, LONG begin, LONG end, LONG first, LONG last, Emit emit) {
        // Include the following character for the direction of a space at a soft wrap.
        LONG moved{};
        THROW_IF_FAILED(range.MoveEnd(tomCharacter, 1, &moved));
        wil::unique_bstr value;
        THROW_IF_FAILED(range.GetText(value.put()));
        const auto* text = value.get();
        const int length = static_cast<int>(SysStringLen(value.get()));
        if (!length) { return; }
        arrange(text, length, end - begin);
        const auto point = [&](LONG pos, LONG edge) { return coordinate(range, text, begin, pos, edge); };
        LONG left = -1, right = -1;
        const auto finish = [&] {
            if (left < 0) { return; }
            float x = point(left, TA_LEFT);
            // At the left inset TOM can collapse a wrapped RTL space onto its neighbour.
            if (left > 0 && left + 1 == end - begin && left + 1 < length && text[left] == L' ' &&
                (levels[order.front()] & 1) && x == point(left - 1, TA_LEFT)) {
                x -= space_width();
            }
            emit(x, point(right, TA_RIGHT));
            left = -1;
        };
        for (int i : order) {
            const LONG from = items[i].iCharPos, to = std::min<LONG>(items[i + 1].iCharPos, end - begin);
            LONG a = std::max(first - begin, from), b = std::min(last - begin, to);
            if (a >= b) { finish(); continue; }
            const bool rtl = (levels[i] & 1) != 0;
            if (rtl ? b < to : a > from) { finish(); }
            while (a < b && invisible(text[a])) { ++a; }
            while (a < b && invisible(text[b - 1])) { --b; }
            if (a < b) {
                if (left < 0) { left = rtl ? b - 1 : a; }
                right = rtl ? a : b - 1;
            }
            if (rtl ? a > from : b < to) { finish(); }
        }
        finish();
    }
};
}

std::vector<TextBox::Selection> TextBox::Host::visible_line(ITextRange2& range) {
    sync();
    const auto clip = box->viewport_bounds(true), origin = box->viewport_bounds();
    const auto left = clip.x - origin.x, right = left + clip.width;
    LONG l{}, t{}, r{}, b{}, hit{};
    THROW_IF_FAILED(range.GetRect(tomClientCoord | tomStart, &l, &t, &r, &b, &hit));
    if (b <= clip.y - origin.y || t >= clip.y - origin.y + clip.height) { return {}; }
    wil::unique_bstr text;
    THROW_IF_FAILED(range.GetText(text.put()));
    const auto length = static_cast<int>(SysStringLen(text.get()));
    if (!length) { return {}; }
    VisualLine line{box->options(), box->host_window()->application().graphics().text_factory().get()};
    line.arrange(text.get(), length, length);
    std::vector<Selection> result;
    // Horizontal clipping can split a bidirectional line into disjoint logical spans.
    // Search each run in logical order, reversing the comparisons for RTL.
    for (size_t i = 0; i < line.levels.size(); ++i) {
        const LONG from = line.items[i].iCharPos, to = line.items[i + 1].iCharPos;
        const bool rtl = (line.levels[i] & 1) != 0;
        const auto boundary = [&](LONG edge, float x) {
            LONG a = from, b = to;
            while (a < b) {
                const LONG mid = a + (b - a) / 2;
                const float pos = VisualLine::coordinate(range, text.get(), 0, mid, edge);
                const bool before = edge == TA_RIGHT ? pos <= x : pos < x;
                if (before != rtl) { a = mid + 1; }
                else { b = mid; }
            }
            return a;
        };
        LONG start = boundary(TA_RIGHT, left), end = boundary(TA_LEFT, right);
        if (start > end) { std::swap(start, end); }
        if (start == end) { continue; }
        if (!result.empty() && result.back().end == start) { result.back().end = end; }
        else { result.push_back({start, end}); }
    }
    return result;
}

std::vector<layout::Rect> TextBox::Host::range_rectangles(LONG first, LONG last) {
    sync();
    std::vector<layout::Rect> result;
    const auto clip = box->viewport_bounds(true);
    if (clip.width <= 0 || clip.height <= 0) { return result; }
    const auto origin = box->viewport_bounds();
    const float x = clip.x - origin.x, y = clip.y - origin.y;
    const float bottom = std::min(y + clip.height, origin.height - box->options().padding);
    if (box->options().multiline) {
        const auto line = send(EM_GETFIRSTVISIBLELINE);
        first = std::max(first, static_cast<LONG>(send(EM_LINEINDEX, line)));
    }
    wil::com_ptr<ITextRange2> range;
    THROW_IF_FAILED(engine.query<ITextDocument2>()->Range2(first, first, range.put()));
    VisualLine line{box->options(), box->host_window()->application().graphics().text_factory().get()};
    while (first < last) {
        THROW_IF_FAILED(range->SetRange(first, first));
        LONG moved{}, begin{}, end{};
        THROW_IF_FAILED(range->Expand(tomLine, &moved));
        THROW_IF_FAILED(range->GetStart(&begin));
        THROW_IF_FAILED(range->GetEnd(&end));
        if (end <= first) { break; }
        LONG l{}, t{}, r{}, b{}, hit{};
        if (!box->options().multiline) {
            // Rich Edit may decline to lay out an extremely wide single line.
            const auto hr = range->GetPoint(tomClientCoord | tomEnd | tomAllowOffClient, &r, &t);
            THROW_IF_FAILED(hr);
            if (hr == S_FALSE) { break; }
        }
        THROW_IF_FAILED(range->GetRect(tomClientCoord | tomStart, &l, &t, &r, &b, &hit));
        if (t >= bottom) { break; }
        const float top = std::max(y, float(t)), height = std::min(bottom, float(b)) - top;
        if (height > 0) {
            line.spans(*range, begin, end, first, last, [&](float left, float right) {
                left = std::max(left, x);
                right = std::min(right, x + clip.width);
                if (right > left) { result.push_back({left, top, right - left, height}); }
            });
        }
        first = end;
    }
    return result;
}
}
