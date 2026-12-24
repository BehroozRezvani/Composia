#include "Find.hpp"
#include <composia/ElementAccessibility.hpp>
#include <commdlg.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

using namespace composia;
using Kind = ElementLayout::Kind;

namespace editor {
namespace {
constexpr float rowHeight = 34, gap = 4, inset = 8;

WPARAM flags(const FindOptions& options, bool forward) {
    return static_cast<WPARAM>((forward ? FR_DOWN : 0) | (options.matchCase ? FR_MATCHCASE : 0) | (options.wholeWord ? FR_WHOLEWORD : 0));
}

std::optional<TextBox::Selection> search(TextBox& box, const std::wstring& query, long from, long to, WPARAM how) {
    FINDTEXTEXW find{{from, to}, query.c_str(), {}};
    if (box.send(EM_FINDTEXTEXW, how, reinterpret_cast<LPARAM>(&find)) < 0 || find.chrgText.cpMax <= find.chrgText.cpMin) { return {}; }
    return TextBox::Selection{find.chrgText.cpMin, find.chrgText.cpMax};
}

std::shared_ptr<ui::Button> tool(const Theme& theme, std::wstring name, wchar_t icon, std::wstring tip, std::function<void()> action, float size = 11) {
    auto button = std::make_shared<ui::Button>(std::move(name), std::move(action));
    button->set_preferred_size({30, 30});
    button->set_renderer(button_renderer(&theme, {.icon = icon, .size = size}));
    button->set_tooltip(std::move(tip));
    return button;
}

std::shared_ptr<ui::Button> text_button(const Theme& theme, IDWriteFactory7* factory, std::wstring name, std::function<void()> action) {
    const float width = text_width(factory, name, 14 * theme.scale) + 26;
    auto button = std::make_shared<ui::Button>(std::move(name), std::move(action));
    button->set_preferred_size({width, 32});
    button->set_renderer(button_renderer(&theme, {.outline = true}));
    return button;
}

std::shared_ptr<Element> make_row() {
    return std::make_shared<Element>(ElementLayout{.kind = Kind::flex, .axis = layout::Axis::horizontal, .gap = gap, .crossAlign = layout::Align::center});
}
}

std::optional<Match> find_match(TextBox& box, const std::wstring& query, bool forward, const FindOptions& options) {
    if (query.empty()) { return {}; }
    const auto selection = box.selection();
    const auto length = static_cast<long>(length_of(box));
    const auto how = flags(options, forward);
    if (const auto next = forward ? search(box, query, selection.end, -1, how) : search(box, query, selection.start, 0, how)) { return Match{*next}; }
    if (!options.wrapAround) { return {}; }
    if (const auto next = forward ? search(box, query, 0, -1, how) : search(box, query, length, 0, how)) { return Match{*next, true}; }
    return {};
}

bool selection_matches(TextBox& box, const std::wstring& query, const FindOptions& options) {
    const auto selection = box.selection();
    if (query.empty() || selection.end <= selection.start) { return false; }
    const auto match = search(box, query, selection.start, -1, flags(options, true));
    return match && match->start == selection.start && match->end == selection.end;
}

std::size_t replace_matches(TextBox& box, const std::wstring& query, std::wstring_view replacement, const FindOptions& options) {
    if (query.empty()) { return 0; }
    const auto text = box.text();
    const auto how = flags(options, true);
    std::wstring result;
    result.reserve(text.size());
    std::size_t count{};
    long from{}, caret{};
    // Search the untouched document, so a replacement that contains the query never matches again.
    while (const auto match = search(box, query, from, -1, how)) {
        if (match->start < from || static_cast<std::size_t>(match->end) > text.size()) { break; }
        result.append(text, static_cast<std::size_t>(from), static_cast<std::size_t>(match->start - from)).append(replacement);
        caret = static_cast<long>(result.size());
        from = match->end;
        ++count;
        if (result.size() > static_cast<std::size_t>(LONG_MAX) / 2) { throw std::runtime_error("The replacements would make the document too large."); }
    }
    if (!count) { return 0; }
    result.append(text, static_cast<std::size_t>(from));
    box.select(0, -1);
    box.replace_selection(result);
    box.select(caret, caret);
    return count;
}

FindBar::FindBar(const Theme& theme, IDWriteFactory7* factory, Actions actions)
    : Panel(theme, {.kind = Kind::stack, .gap = gap, .padding = layout::Insets::all(inset)}, card),
      query_(make_field(theme, L"Find", L"Find")), replacement_(make_field(theme, L"Replace with", L"Replace with")),
      message_(std::make_shared<Caption>(theme, factory, L"", 12.f, true, DWRITE_FONT_WEIGHT_NORMAL, L"find-message")) {
    set_accessibility({.name = L"Find and replace", .automationId = L"find-bar", .controlType = UIA_GroupControlTypeId});
    const auto shared = std::make_shared<Actions>(std::move(actions));
    expand_ = tool(theme, L"Show replace", glyph::down, L"Show or hide replace", [this, shared] { shared->expand(!replacing_); }, 10);
    query_->set_flex_grow(1);
    query_->set_preferred_size({80, 32});
    auto first = make_row();
    first->add(expand_);
    first->add(query_);
    first->add(message_);
    first->add(tool(theme, L"Find next", glyph::down, L"Find next (F3)", [shared] { shared->find(true); }));
    first->add(tool(theme, L"Find previous", glyph::up, L"Find previous (Shift+F3)", [shared] { shared->find(false); }));
    options_ = tool(theme, L"Find options", glyph::more, L"Match case, whole word and wrap around",
        [this, shared] { shared->options(options_->viewport_bounds()); }, 13);
    first->add(options_);
    first->add(tool(theme, L"Close find", glyph::close, L"Close (Esc)", [shared] { shared->close(); }, 10));
    add(first);
    replacement_->set_flex_grow(1);
    replacement_->set_preferred_size({80, 32});
    second_ = make_row();
    auto indent = std::make_shared<Element>();
    indent->set_preferred_size({30, 1});
    second_->add(indent);
    second_->add(replacement_);
    second_->add(text_button(theme, factory, L"Replace", [shared] { shared->replace(); }));
    second_->add(text_button(theme, factory, L"Replace all", [shared] { shared->replaceAll(); }));
    queryChanged_ = query_->on_text_changed([this] { set_message({}); });
}

void FindBar::set_replacing(bool value) {
    if (value == replacing_) { return; }
    replacing_ = value;
    if (value) { add(second_); } else { remove(*second_); }
    auto a = *expand_->accessibility();
    a.name = value ? L"Hide replace" : L"Show replace";
    expand_->set_accessibility(std::move(a));
    expand_->set_renderer(button_renderer(&theme_, {.icon = value ? glyph::up : glyph::down, .size = 10}));
}

float FindBar::height() const noexcept { return 2 * inset + rowHeight + (replacing_ ? rowHeight + gap : 0); }

void FindBar::restyle() {
    for (auto* field : {query_.get(), replacement_.get()}) {
        style_field(*field, theme_);
        field->set_preferred_size({80, 32});
    }
    message_->remeasure();
}

GoToBar::GoToBar(const Theme& theme, IDWriteFactory7* factory, std::function<void()> go, std::function<void()> close)
    : Panel(theme, {.kind = Kind::flex, .axis = layout::Axis::horizontal, .gap = 8, .padding = {12, 8, 8, 8}, .crossAlign = layout::Align::center}, card),
      line_(make_field(theme, L"Line number", L"Line number")),
      label_(std::make_shared<Caption>(theme, factory, L"Go to line")),
      message_(std::make_shared<Caption>(theme, factory, L"", 12.f, true, DWRITE_FONT_WEIGHT_NORMAL, L"go-to-message")) {
    set_accessibility({.name = L"Go to line", .automationId = L"go-to-bar", .controlType = UIA_GroupControlTypeId});
    line_->set_flex_grow(1);
    line_->set_preferred_size({80, 32});
    line_->send(EM_SETLIMITTEXT, 9);
    add(label_);
    add(line_);
    add(message_);
    add(text_button(theme, factory, L"Go to", std::move(go)));
    add(tool(theme, L"Close go to line", glyph::close, L"Close (Esc)", std::move(close), 10));
    changed_ = line_->on_text_changed([this] { set_message({}); });
}

void GoToBar::restyle() {
    style_field(*line_, theme_);
    line_->set_preferred_size({80, 32});
    label_->remeasure();
    message_->remeasure();
}

Scrollbar::Range Scrollbar::range() const {
    if (!field_) { return {}; }
    LONG low{}, high{}, position{}, page{};
    BOOL enabled{};
    auto* services = field_->text_services();
    THROW_IF_FAILED(axis_ == layout::Axis::vertical ? services->TxGetVScroll(&low, &high, &position, &page, &enabled)
                                                    : services->TxGetHScroll(&low, &high, &position, &page, &enabled));
    return {static_cast<float>(std::max(0L, high - page)), static_cast<float>(position), static_cast<float>(page)};
}

void Scrollbar::scroll_to(float position) {
    if (!field_) { return; }
    const auto to = static_cast<LONG>(std::lround(std::clamp(position, 0.f, range().limit)));
    POINT at{};
    field_->send(EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&at));
    (axis_ == layout::Axis::vertical ? at.y : at.x) = to;
    field_->send(EM_SETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&at));
}

std::optional<Scrollbar::Thumb> Scrollbar::thumb() const {
    const auto r = range();
    const float track = (axis_ == layout::Axis::vertical ? bounds().height : bounds().width) - 4;
    if (r.limit <= 0 || r.page <= 0 || track < 24) { return {}; }
    const float length = std::max(24.f, track * r.page / (r.limit + r.page));
    return Thumb{2 + (track - length) * std::clamp(r.position / r.limit, 0.f, 1.f), length};
}

void Scrollbar::paint(ScopedSurfaceDraw& draw) {
    const auto bar = thumb();
    if (!bar) { return; }
    const bool wide = hovered() || grab_;
    const float thick = wide || theme_.contrast ? 6.f : 2.f, outer = breadth - 4;
    const D2D1_RECT_F r = axis_ == layout::Axis::vertical ? D2D1_RECT_F{outer - thick, bar->start, outer, bar->start + bar->length}
                                                          : D2D1_RECT_F{bar->start, outer - thick, bar->start + bar->length, outer};
    draw.context()->FillRoundedRectangle({r, thick / 2, thick / 2}, draw.solid_brush(theme_.tokens.foreground, theme_.contrast ? 1 : grab_ ? .6f : .45f));
}

bool Scrollbar::on_pointer(const PointerEvent& e) {
    if (!field_) { return false; }
    if (e.kind == PointerEvent::Kind::wheel) {
        const float step = e.wheelPages ? range().page : e.wheelLines * field_->options().fontSize * 1.2f;
        scroll_to(range().position - e.wheelDelta * step);
        return true;
    }
    const auto bar = thumb();
    if (e.kind == PointerEvent::Kind::down && e.button == PointerEvent::Button::left && bar) {
        const float at = along(e.position);
        if (at < bar->start || at >= bar->start + bar->length) {
            const auto r = range();
            scroll_to(r.position + (at < bar->start ? -r.page : r.page));
        } else if (capture_pointer()) { grab_ = at - bar->start; }
        return true;
    }
    if (e.kind == PointerEvent::Kind::move && grab_ && bar) {
        const float track = (axis_ == layout::Axis::vertical ? bounds().height : bounds().width) - 4 - bar->length;
        if (track > 0) { scroll_to((along(e.position) - *grab_ - 2) / track * range().limit); }
        return true;
    }
    if (e.kind == PointerEvent::Kind::up && grab_) {
        release_pointer();
        grab_.reset();
        invalidate();
        return true;
    }
    return e.kind == PointerEvent::Kind::down;
}
}
