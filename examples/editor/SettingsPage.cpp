#include "SettingsPage.hpp"
#include <composia/ElementAccessibility.hpp>
#include <composia/Version.hpp>
#include <algorithm>
#include <array>
#include <cmath>

using namespace composia;
using Kind = ElementLayout::Kind;

namespace editor {
namespace {
constexpr std::array sizes{6, 8, 9, 10, 11, 12, 14, 16, 18, 20, 22, 24, 26, 28, 36, 48, 72, 96};

std::vector<std::wstring> font_families(IDWriteFactory7* factory) {
    wil::com_ptr<IDWriteFontCollection> fonts;
    THROW_IF_FAILED(factory->GetSystemFontCollection(fonts.put(), FALSE));
    std::vector<std::wstring> names;
    for (UINT32 i = 0, count = fonts->GetFontFamilyCount(); i < count; ++i) {
        wil::com_ptr<IDWriteFontFamily> family;
        wil::com_ptr<IDWriteLocalizedStrings> strings;
        if (FAILED(fonts->GetFontFamily(i, family.put())) || FAILED(family->GetFamilyNames(strings.put()))) { continue; }
        UINT32 index{}, length{};
        BOOL found{};
        if (FAILED(strings->FindLocaleName(L"en-us", &index, &found)) || !found) { index = 0; }
        if (FAILED(strings->GetStringLength(index, &length)) || length >= LF_FACESIZE) { continue; }
        std::wstring name(length + 1, L'\0');
        if (FAILED(strings->GetString(index, name.data(), length + 1))) { continue; }
        name.resize(length);
        names.push_back(std::move(name));
    }
    std::ranges::sort(names, [](const auto& a, const auto& b) { return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN; });
    return names;
}

ui::Control::Renderer draw_switch(const Theme& theme) {
    return [&theme](ScopedSurfaceDraw& draw, const ui::Control& c, ui::State s, const ui::StyleTokens& t) {
        const auto b = c.bounds();
        const float top = (b.height - 20) / 2;
        const D2D1_ROUNDED_RECT track{{b.width - 40.5f, top + .5f, b.width - .5f, top + 19.5f}, 9.5f, 9.5f};
        auto* dc = draw.context().get();
        if (s.selected) { dc->FillRoundedRectangle(track, draw.solid_brush(t.accent, s.hovered ? .9f : 1)); }
        else { dc->DrawRoundedRectangle(track, draw.solid_brush(theme.muted)); }
        dc->FillEllipse({{b.width - (s.selected ? 10.f : 31.f), top + 10}, s.hovered ? 7.f : 6.f, s.hovered ? 7.f : 6.f},
            draw.solid_brush(s.selected ? t.accentForeground : theme.muted));
        if (s.focusVisible) { draw_focus(draw, {b.width - 46, top - 5, 46, 30}, 5, theme); }
    };
}

ui::Control::Renderer draw_radio(const Theme& theme) {
    return [&theme, label = Label{}](ScopedSurfaceDraw& draw, const ui::Control& c, ui::State s, const ui::StyleTokens& t) mutable {
        const auto b = c.bounds();
        const D2D1_ELLIPSE ring{{14, b.height / 2}, 9.5f, 9.5f};
        auto* dc = draw.context().get();
        if (s.selected) {
            dc->FillEllipse(ring, draw.solid_brush(t.accent));
            dc->FillEllipse({ring.point, s.hovered ? 5.f : 4.f, s.hovered ? 5.f : 4.f}, draw.solid_brush(t.accentForeground));
        } else { dc->DrawEllipse(ring, draw.solid_brush(theme.muted)); }
        label.draw(draw, c.name(), {32, 0, b.width - 34, b.height}, t.foreground, {.size = 14 * theme.scale});
        if (s.focusVisible) { draw_focus(draw, {0, 0, b.width, b.height}, 5, theme); }
    };
}
}

// A line in the document's own font, as Notepad previews it.
class SettingsPage::Sample final : public Element {
public:
    Sample(const Theme& theme, const Settings& settings) : theme_(theme), settings_(settings) {}
    void refresh() {
        layout_.reset();
        set_preferred_size({0, std::ceil(static_cast<float>(settings_.fontSize) * 96 / 72 * 1.6f) + 24});
        invalidate();
    }
private:
    void paint(ScopedSurfaceDraw& draw) override {
        constexpr std::wstring_view text = L"The sound of the harbor at dawn, 06:19.";
        const auto b = bounds();
        if (!layout_) {
            layout_.emplace(draw.text_factory().get(), text, static_cast<float>(settings_.fontSize) * 96 / 72,
                settings_.bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL, settings_.font);
            if (settings_.italic) {
                THROW_IF_FAILED(layout_->layout()->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, {0, static_cast<UINT32>(text.size())}));
            }
            THROW_IF_FAILED(layout_->layout()->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
            THROW_IF_FAILED(layout_->layout()->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
        }
        layout_->resize(std::max(1.f, b.width - 32), std::max(1.f, b.height));
        draw.context()->DrawTextLayout({16, 0}, layout_->layout().get(), draw.solid_brush(theme_.tokens.foreground), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    const Theme& theme_;
    const Settings& settings_;
    std::optional<TextLayout> layout_;
};

SettingsPage::SettingsPage(const Theme& theme, IDWriteFactory7* factory, Settings& settings, Actions actions)
    : Element({.kind = Kind::flex, .axis = layout::Axis::vertical}), theme_(theme), factory_(factory), settings_(settings),
      actions_(std::move(actions)), fonts_(font_families(factory)) {
    set_accessibility({.name = L"Settings", .automationId = L"settings", .controlType = UIA_PaneControlTypeId});
    auto header = std::make_shared<Element>(ElementLayout{.kind = Kind::flex, .axis = layout::Axis::horizontal, .gap = 12,
        .padding = {12, 8, 12, 8}, .crossAlign = layout::Align::center});
    auto back = std::make_shared<ui::Button>(L"Back", [this] { actions_.back(); });
    back->set_preferred_size({36, 32});
    back->set_renderer(button_renderer(&theme_, {.icon = glyph::back, .size = 14}));
    back->set_tooltip(L"Back to the document (Esc)");
    header->add(back);
    header->add(caption(L"Settings", 20, false, DWRITE_FONT_WEIGHT_SEMI_BOLD));
    add(header);

    auto content = std::make_shared<Element>(ElementLayout{.kind = Kind::stack, .gap = 6, .padding = {20, 4, 28, 24}});
    content->add(heading(L"Appearance"));
    themes_ = radios(L"App theme", {L"System", L"Light", L"Dark"}, [this](std::size_t i) { settings_.theme = static_cast<ThemeChoice>(i); });
    content->add(card(L"App theme", L"A contrast theme in Windows always applies", themes_));
    content->add(heading(L"Text"));
    font_ = dropdown(L"Font family", fonts_, [this](std::size_t i) { settings_.font = fonts_[i]; }, 230);
    content->add(card(L"Font family", {}, font_));
    style_ = dropdown(L"Font style", {L"Regular", L"Italic", L"Bold", L"Bold italic"},
        [this](std::size_t i) { settings_.italic = i & 1; settings_.bold = (i & 2) != 0; }, 130);
    content->add(card(L"Font style", {}, style_));
    std::vector<std::wstring> points;
    for (const int size : sizes) { points.push_back(std::to_wstring(size)); }
    size_ = dropdown(L"Font size", std::move(points), [this](std::size_t i) { settings_.fontSize = sizes[i]; }, 130);
    content->add(card(L"Font size", {}, size_));
    auto frame = std::make_shared<Panel>(theme_, ElementLayout{}, Panel::card);
    sample_ = std::make_shared<Sample>(theme_, settings_);
    frame->add(sample_);
    content->add(frame);
    content->add(card(L"Word wrap", L"Fit text within the window", add_switch(L"Word wrap", &Settings::wordWrap)));
    content->add(card(L"Formatting", L"Markdown toolbar and formatted view", add_switch(L"Formatting", &Settings::formatting)));
    content->add(heading(L"Files and tabs"));
    opening_ = radios(L"Opening files", {L"New tab", L"New window"}, [this](std::size_t i) { settings_.openInTabs = i == 0; });
    content->add(card(L"Opening files", L"Where files from Explorer appear", opening_));
    startup_ = radios(L"When the editor starts", {L"Continue", L"Start empty"}, [this](std::size_t i) { settings_.restoreSession = i == 0; });
    content->add(card(L"When the editor starts", L"Continue brings back tabs and unsaved text", startup_));
    content->add(card(L"Recent files", L"List them in the File menu", add_switch(L"Recent files", &Settings::keepRecent)));
    content->add(heading(L"Spelling"));
    content->add(card(L"Spell check", L"Underline mistakes in text and Markdown files", add_switch(L"Spell check", &Settings::spelling)));
    content->add(card(L"Autocorrect", L"Fix slips such as \u201Cteh\u201D while typing. Undo brings them back", add_switch(L"Autocorrect", &Settings::autocorrect)));
    content->add(heading(L"Printing"));
    content->add(card(L"Header", L"&f file, &p page, &d date, &t time, &l &c &r align", field(L"Header", &PageSetup::header)));
    content->add(card(L"Footer", L"The same codes at the foot of each page", field(L"Footer", &PageSetup::footer)));
    content->add(heading(L"About"));
    content->add(card(L"Composia Editor", L"Built with Composia " COMPOSIA_VERSION_STRING, std::make_shared<Element>()));

    scroll_ = std::make_shared<ui::ScrollView>(L"Settings");
    scroll_->set_focusable(false);
    scroll_->set_preferred_size({0, 0});
    scroll_->set_flex_grow(1);
    scroll_->set_content(content);
    add(scroll_);
    refresh();
}

ui::Toggle& SettingsPage::toggle(bool Settings::* member) noexcept {
    return *std::ranges::find(toggles_, member, &decltype(toggles_)::value_type::first)->second;
}

void SettingsPage::commit(const std::function<void()>& change) {
    if (refreshing_) { return; }
    change();
    sample_->refresh();
    actions_.changed();
}

std::shared_ptr<composia::Text> SettingsPage::caption(std::wstring text, float size, bool muted, DWRITE_FONT_WEIGHT weight) {
    return captions_.emplace_back(make_caption(theme_, std::move(text), size, muted, weight)).text;
}

std::shared_ptr<Element> SettingsPage::heading(std::wstring text) {
    auto result = caption(std::move(text), 14, false, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    auto a = *result->accessibility();
    a.controlType = UIA_HeaderControlTypeId;
    result->set_accessibility(std::move(a));
    return result;
}

std::shared_ptr<Element> SettingsPage::card(std::wstring title, std::wstring detail, std::shared_ptr<Element> control) {
    auto panel = std::make_shared<Panel>(theme_, ElementLayout{.kind = Kind::flex, .axis = layout::Axis::horizontal, .gap = 12,
        .padding = {16, 12, 16, 12}, .crossAlign = layout::Align::center}, Panel::card);
    auto words = std::make_shared<Element>(ElementLayout{.kind = Kind::stack, .gap = 1});
    words->set_flex_grow(1);
    words->add(caption(std::move(title)));
    if (!detail.empty()) { words->add(caption(std::move(detail), 12, true)); }
    panel->add(words);
    control->set_flex_shrink(false);   // A narrow window shortens the words instead.
    panel->add(std::move(control));
    return panel;
}

std::shared_ptr<ui::Dropdown> SettingsPage::dropdown(std::wstring name, std::vector<std::wstring> choices,
                                                     std::function<void(std::size_t)> chosen, float width) {
    auto box = std::make_shared<ui::Dropdown>(std::move(name), ui::Items::strings(std::move(choices)), 32.f, 320.f);
    box->set_preferred_size({width, 32});
    box->set_renderer([this, label = Label{}, arrow = Label{}](ScopedSurfaceDraw& draw, const ui::Control& c, ui::State s, const ui::StyleTokens& t) mutable {
        const auto b = c.bounds();
        const D2D1_ROUNDED_RECT face{{.5f, .5f, b.width - .5f, b.height - .5f}, 4, 4};
        draw.context()->FillRoundedRectangle(face, draw.solid_brush(s.hovered ? t.hover : theme_.page));
        draw.context()->DrawRoundedRectangle(face, draw.solid_brush(t.border));
        label.draw(draw, static_cast<const ui::Dropdown&>(c).selected_text(), {12, 0, b.width - 44, b.height}, t.foreground, {.size = 14 * theme_.scale});
        constexpr wchar_t down[]{glyph::down, 0};
        arrow.draw(draw, down, {b.width - 30, 0, 20, b.height}, theme_.muted, {.size = 10, .icon = true, .align = Label::Align::center});
        if (s.focusVisible) { draw_focus(draw, {0, 0, b.width, b.height}, 4, theme_); }
    });
    // Only the rows on screen draw, so a handful of labels serves every font there is.
    box->set_row_renderer([this, labels = std::array<Label, 16>{}](ScopedSurfaceDraw& draw, std::size_t row, std::wstring_view text,
                                                                   layout::Size size, ui::State s, const ui::StyleTokens& t) mutable {
        const D2D1_ROUNDED_RECT face{{4, 1, size.width - 4, size.height - 1}, 4, 4};
        const bool lit = s.selected || s.hovered;
        if (lit) { draw.context()->FillRoundedRectangle(face, draw.solid_brush(theme_.contrast ? t.accent : t.foreground, theme_.contrast ? 1 : .08f)); }
        labels[row % labels.size()].draw(draw, text, {14, 0, size.width - 22, size.height}, lit && theme_.contrast ? t.accentForeground : t.foreground,
            {.size = 14 * theme_.scale});
    });
    connections_.push_back(box->on_selection([this, chosen = std::move(chosen)](ui::List::Index i) {
        if (i) { commit([&] { chosen(*i); }); }
    }));
    return box;
}

std::shared_ptr<ui::Toggle> SettingsPage::add_switch(std::wstring name, bool Settings::* member) {
    auto control = std::make_shared<ui::Toggle>(std::move(name), settings_.*member);
    control->set_preferred_size({52, 32});
    control->set_renderer(draw_switch(theme_));
    connections_.push_back(control->on_change([this, member](bool value) { commit([&] { settings_.*member = value; }); }));
    toggles_.emplace_back(member, control);
    return control;
}

std::shared_ptr<TextBox> SettingsPage::field(std::wstring name, std::wstring PageSetup::* member) {
    auto box = make_field(theme_, std::move(name), L"None");
    box->set_text(settings_.page.*member);
    box->set_max_length(200);
    connections_.push_back(box->on_text_changed([this, member, text = box.get()] {
        if (settings_.page.*member != text->text()) { commit([&] { settings_.page.*member = text->text(); }); }
    }));
    fields_.emplace_back(member, box);
    return box;
}

std::shared_ptr<ui::RadioGroup> SettingsPage::radios(std::wstring name, std::vector<std::wstring> labels, std::function<void(std::size_t)> chosen) {
    const auto count = labels.size();
    std::vector<float> widths;
    for (const auto& label : labels) { widths.push_back(text_width(factory_, label, 14 * theme_.scale) + 44); }
    auto group = std::make_shared<ui::RadioGroup>(std::move(name), std::move(labels), 0, layout::Axis::horizontal);
    for (std::size_t i = 0; i < count; ++i) {
        group->option(i).set_preferred_size({widths[i], 30});
        group->option(i).set_renderer(draw_radio(theme_));
    }
    connections_.push_back(group->on_selection([this, chosen = std::move(chosen)](std::size_t i) { commit([&] { chosen(i); }); }));
    return group;
}

void SettingsPage::refresh() {
    refreshing_ = true;
    const auto done = wil::scope_exit([&] { refreshing_ = false; });
    themes_->select(static_cast<std::size_t>(settings_.theme));
    opening_->select(settings_.openInTabs ? 0 : 1);
    startup_->select(settings_.restoreSession ? 0 : 1);
    for (const auto& [member, control] : toggles_) { control->set_checked(settings_.*member); }
    const auto font = std::ranges::find_if(fonts_, [&](const auto& name) { return _wcsicmp(name.c_str(), settings_.font.c_str()) == 0; });
    font_->set_selected(font == fonts_.end() ? ui::List::Index{} : static_cast<std::size_t>(font - fonts_.begin()));
    style_->set_selected(static_cast<std::size_t>(settings_.bold ? 2 : 0) + (settings_.italic ? 1 : 0));
    const auto size = std::ranges::lower_bound(sizes, settings_.fontSize);
    size_->set_selected(size == sizes.end() ? sizes.size() - 1 : static_cast<std::size_t>(size - sizes.begin()));
    for (auto* box : {font_.get(), style_.get(), size_.get()}) { box->set_popup_tokens(theme_.tokens); }
    for (const auto& [member, box] : fields_) {
        style_field(*box, theme_);
        box->set_preferred_size({230, 32});
        if (!box->focused() && box->text() != settings_.page.*member) { box->set_text(settings_.page.*member); }
    }
    for (const auto& text : captions_) { text.restyle(theme_); }
    sample_->refresh();
}

void SettingsPage::paint(ScopedSurfaceDraw& draw) {
    draw.context()->FillRectangle({0, 0, bounds().width, bounds().height}, draw.solid_brush(theme_.page));
}
}
