#include "Editor.hpp"
#include "Text.hpp"
#include <composia/Accessible.hpp>
#include <winrt/Windows.Foundation.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <format>
#include <numeric>

using namespace composia;
using Kind = ElementLayout::Kind;

namespace editor {
namespace {
constexpr float menuHeight = 38, statusHeight = 28, padding = 14;
constexpr int zoomLowest = 10, zoomHighest = 500, zoomStep = 10;
constexpr std::size_t closedLimit = 10;
constexpr std::array menuNames{L"File", L"Edit", L"View"};

std::wstring grouped(std::size_t number) {
    auto digits = std::to_wstring(number);
    for (auto at = static_cast<std::ptrdiff_t>(digits.size()) - 3; at > 0; at -= 3) { digits.insert(static_cast<std::size_t>(at), L","); }
    return digits;
}

// Characters that steer how right-to-left and joined text is shown.
struct Control { wchar_t character; const wchar_t* label; };
constexpr Control controls[]{{0x200E, L"&Left-to-right mark"}, {0x200F, L"&Right-to-left mark"}, {0x200D, L"Zero width &joiner"},
    {0x200C, L"Zero width &non-joiner"}, {0x202A, L"Start of left-to-right &embedding"}, {0x202B, L"Start of right-to-left e&mbedding"},
    {0x202D, L"Start of left-to-right &override"}, {0x202E, L"Start of right-to-left o&verride"}, {0x202C, L"&Pop directional formatting"}};

// Notepad checks prose and leaves code alone.
bool prose(const std::filesystem::path& path) {
    const auto extension = path.extension().wstring();
    return extension.empty() || std::ranges::any_of(std::array{L".txt", L".md", L".markdown", L".srt", L".lrc", L".lic"},
        [&](const wchar_t* known) { return _wcsicmp(known, extension.c_str()) == 0; });
}

std::filesystem::file_time_type write_time(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::last_write_time(path, error);
}
}

bool Page::modified() const {
    if (!field->modified()) { return false; }
    const auto length = length_of(*field);
    if (length != savedLength) { return true; }
    return length != 0 && std::hash<std::wstring>{}(field->text()) != savedHash;
}

void Page::mark_saved(std::wstring_view text) {
    field->mark_saved();
    savedLength = text.size();
    savedHash = std::hash<std::wstring_view>{}(text);
}

std::wstring Page::name() const {
    if (!path.empty()) { return path.filename().wstring(); }
    auto text = text_range(*field, 0, 60);
    const auto start = text.find_first_not_of(L" \t\r");
    if (start == text.npos) { return L"Untitled"; }
    text = text.substr(start, text.find(L'\r', start) - start);
    return text.size() > 32 ? text.substr(0, 32) : text;
}

// The document area. Its menu request arrives here from whichever text box is showing.
class Editor::Body final : public Element {
public:
    explicit Body(std::function<void(const ContextMenuEvent&)> menu) : Element({Kind::canvas}), menu_(std::move(menu)) {}
private:
    bool on_context_menu(const ContextMenuEvent& e) override { menu_(e); return true; }
    std::function<void(const ContextMenuEvent&)> menu_;
};

// A name in the menu row. While a menu is open, the pointer moves between them as in Windows.
class Editor::MenuHead final : public ui::Pressable {
public:
    MenuHead(const Theme& theme, std::wstring name, std::function<void()> open, std::function<void()> hover)
        : Pressable(std::move(name), UIA_MenuItemControlTypeId), open_(std::move(open)), hover_(std::move(hover)) {
        auto a = *accessibility();
        a.expansion = ElementAccessibility::Switch{false, [this](bool value) { if (value) { open_(); } }};
        set_accessibility(std::move(a));
        set_focus_on_press(false);
        set_renderer([this, draw = button_renderer(&theme, {})](ScopedSurfaceDraw& d, const Control& c, ui::State s, const ui::StyleTokens& t) {
            s.hovered |= accessibility()->expansion->on;
            draw(d, c, s, t);
        });
    }
    void set_open(bool value) {
        auto a = *accessibility();
        a.expansion->on = value;
        set_accessibility(std::move(a));
        invalidate();
    }
private:
    void activate() override { open_(); }
    void on_hover_changed(bool inside) override {
        Pressable::on_hover_changed(inside);
        if (inside) { hover_(); }
    }
    std::function<void()> open_, hover_;
};

Editor::Editor(Workspace& workspace)
    : Editor(workspace, std::make_shared<ui::StyleScope>(std::nullopt, ElementLayout{Kind::canvas})) {}

Editor::Editor(Workspace& workspace, std::shared_ptr<ui::StyleScope> root)
    : ElementWindow(workspace.application(), L"Composia Editor", 900, 640, root,
          Options{.style = {}, .extendedStyle = WS_EX_ACCEPTFILES, .frame = Frame::resizable_borderless}),
      workspace_(workspace), theme_(Theme::from(application().appearance(), workspace.settings.theme)), root_(std::move(root)) {
    build();
    set_frame_hit_test([this](layout::Point p) -> LRESULT {
        const auto* hit = elements().hit_test(p);
        return p.y < TitleBar::height ? titleBar_->frame_hit(hit) : HTCLIENT;
    });
    keys_ = on_key_preview([this](const KeyEvent& e) { return on_shortcut(e); });
    destroyed_ = on_destroy([this] {
        // Only the default session answers for files from Explorer. See main.cpp.
        RemovePropW(hwnd(), mark);
        workspace_.window_destroyed(*this);
    });
    if (workspace.shared) { THROW_IF_WIN32_BOOL_FALSE(SetPropW(hwnd(), mark, reinterpret_cast<HANDLE>(1))); }
    apply_settings();
}

Editor::~Editor() = default;

void Editor::build() {
    auto* factory = application().graphics().text_factory().get();
    const auto of = [this](Tab& tab) -> Page& {
        return **std::ranges::find(pages_, &tab, [](const auto& page) { return page->tab.get(); });
    };
    titleBar_ = std::make_shared<TitleBar>(theme_, TitleBar::Actions{
        .add = [this] { run(Command::newTab); },
        .select = [this, of](Tab& tab) { activate(of(tab)); },
        .close = [this, of](Tab& tab) { guard([&] { close(of(tab)); }); },
        .moved = [this](std::size_t from, std::size_t to) {
            auto page = std::move(pages_[from]);
            pages_.erase(pages_.begin() + static_cast<std::ptrdiff_t>(from));
            pages_.insert(pages_.begin() + static_cast<std::ptrdiff_t>(to), std::move(page));
        },
        .dropped = [this, of](Tab& tab, layout::Point at) {
            POINT screen{std::lround(at.x * scale()), std::lround(at.y * scale())};
            ClientToScreen(hwnd(), &screen);
            workspace_.drop(*this, of(tab), screen);
        },
        .menu = [this, of](Tab& tab, layout::Rect at, bool keyboard) {
            activate(of(tab));
            const bool last = pages_.back()->tab.get() == &tab;
            menu_.show(*this, at, L"Tab", {entry(Command::closeTab), entry(Command::closeRight, !last),
                entry(Command::closeOthers, pages_.size() > 1), {}, entry(Command::reopenTab, !workspace_.closed.empty())}, keyboard);
        }});

    menuRow_ = std::make_shared<Panel>(theme_, ElementLayout{.kind = Kind::flex, .axis = layout::Axis::horizontal,
        .gap = 2, .padding = {8, 4, 8, 4}}, Panel::bottom);
    menuRow_->set_accessibility({.name = L"Menu", .automationId = L"menu-bar", .controlType = UIA_MenuBarControlTypeId});
    for (std::size_t i = 0; i < heads_.size(); ++i) {
        heads_[i] = std::make_shared<MenuHead>(theme_, menuNames[i], [this, i] { open_menu(i, focus_visible()); },
            [this, i] { if (openMenu_ && *openMenu_ != i) { open_menu(i, false); } });
        menuRow_->add(heads_[i]);
    }
    build_tools();
    auto space = std::make_shared<Element>();
    space->set_flex_grow(1);
    menuRow_->add(space);
    gear_ = std::make_shared<ui::Button>(L"Settings", [this] { show_settings(true); });
    gear_->set_preferred_size({36, 30});
    gear_->set_focus_on_press(false);
    gear_->set_renderer(button_renderer(&theme_, {.icon = glyph::settings, .size = 15}));
    gear_->set_tooltip(L"Settings");
    menuRow_->add(gear_);

    body_ = std::make_shared<Body>([this](const ContextMenuEvent& e) { context_menu(e); });
    vertical_ = std::make_shared<Scrollbar>(theme_, layout::Axis::vertical);
    horizontal_ = std::make_shared<Scrollbar>(theme_, layout::Axis::horizontal);
    vertical_->set_z_index(1);
    horizontal_->set_z_index(1);
    body_->add(vertical_);
    body_->add(horizontal_);

    find_ = std::make_shared<FindBar>(theme_, factory, FindBar::Actions{
        .find = [this](bool forward) { find(forward); },
        .replace = [this] { replace(); },
        .replaceAll = [this] { guard([this] { replace_all(); }); },
        .close = [this] { hide_bars(); },
        .expand = [this](bool value) { show_find(value); },
        .options = [this](layout::Rect anchor) {
            const auto& options = workspace_.settings.find;
            menu_.show(*this, anchor, L"Find options", {entry(Command::matchCase, true, options.matchCase),
                entry(Command::wholeWord, true, options.wholeWord), entry(Command::wrapAround, true, options.wrapAround)}, focus_visible());
        }});
    find_->set_z_index(2);
    goTo_ = std::make_shared<GoToBar>(theme_, factory, [this] { run(Command::goTo); }, [this] { hide_bars(); });
    goTo_->set_z_index(2);

    statusBar_ = std::make_shared<Panel>(theme_, ElementLayout{.kind = Kind::flex, .axis = layout::Axis::horizontal,
        .gap = 28, .padding = {16, 0, 16, 0}, .crossAlign = layout::Align::center}, Panel::top);
    statusBar_->set_accessibility({.name = L"Status bar", .automationId = L"status-bar", .controlType = UIA_StatusBarControlTypeId});
    constexpr std::array ids{L"position", L"characters", L"kind", L"zoom", L"line-ending", L"encoding"};
    for (std::size_t i = 0; i < status_.size(); ++i) {
        if (i == zoomLevel) {
            auto space = std::make_shared<Element>();
            space->set_flex_grow(1);
            statusBar_->add(space);
        }
        status_[i] = std::make_shared<Caption>(theme_, factory, L"", 12.f, true, DWRITE_FONT_WEIGHT_NORMAL, std::wstring{L"status-"} + ids[i]);
        statusBar_->add(status_[i]);
    }

    root_->add(titleBar_);
    root_->add(menuRow_);
    root_->add(body_);
    root_->add(statusBar_);

    menu_.chosen = [this](unsigned id) { run(static_cast<Command>(id)); };
    menu_.sideways = [this](bool forward) {
        if (openMenu_) { open_menu((*openMenu_ + (forward ? 1 : heads_.size() - 1)) % heads_.size(), true); }
    };
    menu_.closed = [this](PopupWindow::CloseReason) {
        if (const auto open = std::exchange(openMenu_, std::nullopt)) { heads_[*open]->set_open(false); }
    };
}

void Editor::build_tools() {
    tools_ = std::make_shared<Element>(ElementLayout{.kind = Kind::stack, .axis = layout::Axis::horizontal, .gap = 2, .padding = {14, 0, 0, 0}});
    tools_->set_accessibility({.name = L"Formatting", .automationId = L"formatting", .controlType = UIA_ToolBarControlTypeId});
    const auto tool = [this](Command command, wchar_t icon, std::function<void()> action) {
        auto button = std::make_shared<ui::Button>(without_access_key(menu_label(command)), std::move(action));
        button->set_preferred_size({34, 30});
        button->set_focus_on_press(false);
        button->set_renderer(button_renderer(&theme_, {.icon = icon, .size = 14}));
        const auto keys = shortcut_text(command);
        button->set_tooltip(without_access_key(menu_label(command)) + (keys.empty() ? L"" : L" (" + std::wstring{keys} + L")"));
        tools_->add(button);
        return button;
    };
    const auto menu = [this, tool](std::wstring name, wchar_t icon, std::vector<Command> commands) {
        auto place_of = std::make_shared<std::weak_ptr<Element>>();
        auto button = tool(commands.front(), icon, [this, place_of, name, commands] {
            std::vector<MenuEntry> entries;
            for (const auto command : commands) { entries.push_back(entry(command)); }
            if (const auto from = place_of->lock()) { menu_.show(*this, from->viewport_bounds(), name, std::move(entries), focus_visible()); }
        });
        auto a = *button->accessibility();
        a.name = name;
        button->set_accessibility(std::move(a));
        button->set_tooltip(name);
        *place_of = button;
    };
    menu(L"Headings", glyph::heading, {Command::heading1, Command::heading2, Command::heading3, Command::body});
    menu(L"Lists", glyph::list, {Command::bullets, Command::numbers});
    for (const auto& [command, icon] : {std::pair{Command::bold, glyph::bold}, {Command::italic, glyph::italic}, {Command::struck, glyph::struck},
             {Command::link, glyph::link}, {Command::table, glyph::table}, {Command::clearFormat, glyph::eraser}}) {
        tool(command, icon, [this, command = command] { run(command); });
    }
    reading_ = std::make_shared<ui::Toggle>(L"Formatted view");
    reading_->set_preferred_size({34, 30});
    reading_->set_focus_on_press(false);
    reading_->set_renderer(button_renderer(&theme_, {.icon = glyph::reading, .size = 14}));
    reading_->set_tooltip(L"Switch between formatted Markdown and its text");
    readingChanged_ = reading_->on_change([this](bool value) { if (active_ && active_->formatted != value) { show_formatted(value); } });
    tools_->add(reading_);
    menuRow_->add(tools_);
}

// ---- Appearance and layout

void Editor::apply_settings() {
    theme_ = Theme::from(application().appearance(), workspace_.settings.theme);
    root_->set_tokens(theme_.tokens);
    set_dark_title_bar(theme_.dark);
    set_dark_tooltips(theme_.dark);
    // Mica shows through the title bar. Everything below paints its own background.
    const bool material = !theme_.contrast && set_backdrop(Backdrop::mica);
    elements().set_background(material ? std::nullopt : std::optional{theme_.base});
    for (const auto& page : pages_) { style(*page); }
    if (tools_->parent() && !workspace_.settings.formatting) { menuRow_->remove(*tools_); }
    if (!tools_->parent() && workspace_.settings.formatting) { menuRow_->insert(heads_.size(), tools_); }
    if (active_) { present(); }
    find_->restyle();
    goTo_->restyle();
    for (const auto& field : status_) { field->remeasure(); }
    for (const auto& head : heads_) {
        head->set_preferred_size({text_width(application().graphics().text_factory().get(), head->name(), 14 * theme_.scale) + 22, 30});
    }
    if (statusBar_->parent() && !workspace_.settings.statusBar) { root_->remove(*statusBar_); }
    if (!statusBar_->parent() && workspace_.settings.statusBar && !settings_page()) { root_->add(statusBar_); }
    if (page_) { page_->refresh(); }
    proofread();
    arrange();
    refresh();
    root_->invalidate();
}

void Editor::style(Page& page) {
    const auto& settings = workspace_.settings;
    auto look = page.field->options();
    look.fontFamily = settings.font;
    look.fontSize = static_cast<float>(settings.fontSize) * 96 / 72 * static_cast<float>(zoom_) / 100;
    look.fontWeight = settings.bold ? FW_BOLD : FW_NORMAL;
    look.italic = settings.italic;
    look.foreground = colorref(theme_.tokens.foreground);
    look.background = colorref(theme_.page);
    look.selectionColor = colorref(theme_.tokens.accent);
    look.selectedTextColor = colorref(theme_.tokens.accentForeground);
    page.field->set_style(look);
    page.field->set_word_wrap(settings.wordWrap);
}

void Editor::on_appearance_changed() { apply_settings(); }

void Editor::on_resize() {
    arrange();
    ElementWindow::on_resize();
}

void Editor::arrange() {
    if (!titleBar_) { return; }   // The base class sizes itself before the tree exists.
    const auto [x, y, width, height] = client_bounds();
    const float row = std::ceil(menuHeight * std::max(1.f, theme_.scale * .9f));
    const float foot = statusBar_->parent() ? std::ceil(statusHeight * std::max(1.f, theme_.scale)) : 0;
    const float top = TitleBar::height + row, body = std::max(0.f, height - top - foot);
    titleBar_->arrange(width, IsZoomed(hwnd()) != FALSE);
    place(*menuRow_, {0, TitleBar::height, width, row});
    place(*body_, {0, top, width, body});
    place(*statusBar_, {0, height - foot, width, foot});
    if (page_) { place(*page_, {0, TitleBar::height, width, std::max(0.f, height - TitleBar::height)}); }
    if (active_) { place(*active_->field, {0, 0, width, body}); }
    if (view_) { place(*view_, {0, 0, width, body}); }
    const float bar = Scrollbar::breadth;
    place(*vertical_, {width - bar, 0, bar, std::max(0.f, body - bar)});
    place(*horizontal_, {0, body - bar, std::max(0.f, width - bar), bar});
    const float card = std::min(width - 24, 560 * std::max(1.f, theme_.scale * .85f));
    place(*find_, {(width - card) / 2, 8, card, find_->height()});
    const float narrow = std::min(width - 24, 420 * std::max(1.f, theme_.scale * .85f));
    place(*goTo_, {(width - narrow) / 2, 8, narrow, 50});
}

void Editor::show_settings(bool show) {
    if (show == (settings_page() != nullptr)) { return; }
    if (show) {
        hide_bars();
        if (!page_) {
            page_ = std::make_shared<SettingsPage>(theme_, application().graphics().text_factory().get(), workspace_.settings,
                SettingsPage::Actions{.changed = [this] { workspace_.apply(); }, .back = [this] { show_settings(false); }});
        }
        page_->refresh();
        root_->add(page_);
        for (const auto& part : {std::shared_ptr<Element>{menuRow_}, std::shared_ptr<Element>{body_}}) { root_->remove(*part); }
        if (statusBar_->parent()) { root_->remove(*statusBar_); }
        arrange();
        focus_element(*page_->children().front()->children().front());
        return;
    }
    root_->add(menuRow_);
    root_->add(body_);
    if (workspace_.settings.statusBar) { root_->add(statusBar_); }
    if (active_) { focus_element(document()); }
    root_->remove(*page_);
    arrange();
}

// ---- Pages

Page& Editor::add_page(Document document, std::filesystem::path path) {
    auto page = std::make_unique<Page>();
    page->path = std::move(path);
    page->encoding = document.encoding;
    page->ending = document.ending;
    page->written = write_time(page->path);
    page->id = workspace_.next_id();
    TextBox::Options options{.name = L"Document", .multiline = true, .padding = padding, .wordWrap = workspace_.settings.wordWrap};
    page->field = std::make_shared<TextBox>(std::move(options), document.text);
    page->mark_saved(document.text);
    page->tab = std::make_shared<Tab>(theme_);
    const auto index = active_ ? static_cast<std::size_t>(std::ranges::find(pages_, active_, [](const auto& p) { return p.get(); }) - pages_.begin()) + 1 : 0;
    auto& added = *page;
    adopt(std::move(page), index);
    return added;
}

void Editor::restore_page(const SavedTab& saved, Document document) {
    auto& page = add_page(std::move(document), saved.path);
    page.id = saved.id;
    page.written = std::filesystem::file_time_type{std::filesystem::file_time_type::duration{saved.written}};
    if (saved.unsaved) {
        // The text differs from the file, or from nothing for a document never saved.
        page.stale = false;
        page.savedLength = saved.path.empty() ? 0 : SIZE_MAX;
        page.field->send(EM_SETMODIFY, TRUE);
        page.tab->set_modified(page.modified());
        update_title();
    }
    page.field->select(saved.start, saved.end);
}

void Editor::adopt(std::unique_ptr<Page> page, std::size_t index) {
    auto& added = *page;
    // The colors and callbacks belong to the window that shows the page.
    if (&added.tab->theme() != &theme_) { added.tab = std::make_shared<Tab>(theme_); }
    added.field->set_painter([this](ScopedSurfaceDraw& draw, TextBox& box) {
        const auto b = box.bounds();
        auto* dc = draw.context().get();
        dc->FillRectangle({0, 0, b.width, b.height}, draw.solid_brush(theme_.page));
        // Rich Edit hides the selection while a search field has the keyboard.
        if (!box.focused()) {
            for (const auto& r : box.selection_rectangles()) {
                dc->FillRectangle({r.x, r.y, r.x + r.width, r.y + r.height}, draw.solid_brush(theme_.tokens.accent, .35f));
            }
        }
        box.draw_text(draw);
        if (proof_ && &box == active_->field.get()) { proof_->draw(draw, theme_.contrast ? theme_.tokens.foreground : theme_.dark ? 0xFF7B72 : 0xD13438); }
        box.draw_caret(draw);
    });
    style(added);
    watch(added);
    pages_.insert(pages_.begin() + static_cast<std::ptrdiff_t>(std::min(index, pages_.size())), std::move(page));
    titleBar_->insert(index, added.tab);
    activate(added);
}

std::unique_ptr<Page> Editor::take(Page& page) {
    const auto found = std::ranges::find(pages_, &page, [](const auto& p) { return p.get(); });
    const auto index = static_cast<std::size_t>(found - pages_.begin());
    if (pages_.size() > 1 && active_ == &page) { activate(*pages_[index ? index - 1 : 1]); }
    auto held = std::move(pages_[index]);
    pages_.erase(pages_.begin() + static_cast<std::ptrdiff_t>(index));
    held->changed.disconnect();
    held->moved.disconnect();
    if (held->field->parent()) { body_->remove(*held->field); }
    titleBar_->remove(*held->tab);
    if (pages_.empty()) {
        active_ = nullptr;
        vertical_->attach(nullptr);
        horizontal_->attach(nullptr);
        closing_ = true;
        PostMessageW(hwnd(), WM_CLOSE, 0, 0);
    }
    return held;
}

void Editor::watch(Page& page) {
    page.changed = page.field->on_text_changed([this, &page] {
        page.stale = true;
        workspace_.touch();
        if (proof_ && &page == active_) { proof_->text_changed(); }
        page.tab->set_modified(page.modified());
        page.tab->set_title(page.name());
        if (&page == active_) { update_title(); refresh(); }
    });
    page.moved = page.field->on_selection_changed([this, &page] {
        if (&page == active_) { refresh(); }
        workspace_.touch();
    });
    page.tab->set_title(page.name());
    page.tab->set_modified(page.modified());
}

void Editor::activate(Page& page) {
    const bool typing = !active_ || active_->field->focused() || !focused();
    if (active_ != &page) {
        if (active_ && active_->field->parent()) { body_->remove(*active_->field); }
        active_ = &page;
        body_->insert(0, page.field);
        vertical_->attach(page.field);
        horizontal_->attach(page.field);
        titleBar_->activate(*page.tab);
        arrange();
        present();
        proofread();
        update_title();
        refresh();
        workspace_.touch();
    }
    show_settings(false);
    // A tab chosen with the arrows keeps the keyboard in the strip.
    if (typing) {
        auto& target = formatted_view() ? view_->focus_target() : *page.field;
        elements().focus(&target);
        if (focused()) { focus_element(target); }
    }
}

void Editor::load(const std::filesystem::path& path, std::optional<Encoding> encoding) {
    auto document = read_document(path, encoding);
    // A file that starts with .LOG is a diary. Opening it adds the time below what is there.
    const bool diary = !encoding && (document.text == L".LOG" || document.text.starts_with(L".LOG\r"));
    // An untouched empty tab makes way for the file, and a new encoding reads the same file again.
    auto* replaced = active_ && active_->path.empty() && !active_->modified() && !length_of(*active_->field) ? active_ : nullptr;
    for (const auto& page : pages_) { if (same_file(page->path, path) && !page->modified()) { replaced = page.get(); } }
    if (!replaced) { add_page(std::move(document), path); }
    else { reload(*replaced, std::move(document), path); }
    if (diary) {
        auto& field = *active_->field;
        const auto end = static_cast<long>(length_of(field));
        field.select(end, end);
        field.replace_selection(L"\r" + time_and_date() + L"\r");
    }
}

void Editor::reload(Page& page, Document document, const std::filesystem::path& path) {
    page.path = path;
    page.encoding = document.encoding;
    page.ending = document.ending;
    page.written = write_time(path);
    const bool mirrored = right_to_left(*page.field);
    page.field->set_text(document.text);
    set_right_to_left(*page.field, mirrored);
    page.mark_saved(document.text);
    page.field->select(0, 0);
    page.tab->set_title(page.name());
    page.tab->set_modified(false);
    activate(page);
    proofread();
    update_title();
    refresh();
}

bool Editor::save(Page& page, bool choosePath) {
    auto path = page.path;
    auto encoding = page.encoding;
    if (choosePath || path.empty()) {
        const auto choice = workspace_.dialogs.save(hwnd(), path, path.empty() ? page.name() : path.filename().wstring(), encoding);
        if (choice.path.empty()) { return false; }
        path = choice.path;
        encoding = choice.encoding;
    } else if (page.written != std::filesystem::file_time_type{} && write_time(path) != page.written &&
               write_time(path) != std::filesystem::file_time_type::min()) {
        const Question changed{L"Another program changed " + page.name(), L"Saving replaces those changes with this document.", L"Save anyway"};
        if (workspace_.dialogs.ask(hwnd(), changed) != Answer::yes) { return false; }
    }
    Document document{page.field->text(), encoding, page.ending};
    if (!representable(document.text, encoding)) {
        const Question lossy{L"Some characters cannot be saved as ANSI", L"They would be replaced with question marks. UTF-8 keeps every character.",
            L"Save as UTF-8", L"Save as ANSI"};
        const auto answer = workspace_.dialogs.ask(hwnd(), lossy);
        if (answer == Answer::cancel) { return false; }
        if (answer == Answer::yes) { document.encoding = Encoding::utf8; }
    }
    write_document(path, document);
    page.path = path;
    page.encoding = document.encoding;
    page.written = write_time(path);
    page.mark_saved(document.text);
    page.tab->set_title(page.name());
    page.tab->set_modified(false);
    if (&page == active_) { proofread(); }   // The new name can end or start the checking.
    workspace_.touch();
    workspace_.remember(path);
    update_title();
    refresh();
    return true;
}

bool Editor::close(Page& page) {
    const bool modified = page.modified();
    if (modified) {
        activate(page);
        const Question unsaved{L"Do you want to save changes to " + page.name() + L"?", {}, L"Save", L"Don't save"};
        const auto answer = workspace_.dialogs.ask(hwnd(), unsaved);
        if (answer == Answer::cancel || (answer == Answer::yes && !save(page, false))) { return false; }
    }
    const auto held = take(page);
    auto text = held->field->text();
    if (!held->path.empty() || !text.empty()) {
        // A saved file is read again when it reopens. Only unsaved text is worth keeping.
        const bool unsaved = held->modified();
        workspace_.closed.push_back({held->path, {unsaved || held->path.empty() ? std::move(text) : std::wstring{}, held->encoding, held->ending}, unsaved});
        if (workspace_.closed.size() > closedLimit) { workspace_.closed.erase(workspace_.closed.begin()); }
    }
    return true;
}

void Editor::close_others(Page& keep, bool onlyRight) {
    std::vector<Page*> others;
    bool after = !onlyRight;
    for (const auto& page : pages_) {
        if (page.get() == &keep) { after = true; }
        else if (after) { others.push_back(page.get()); }
    }
    for (auto* page : others) { if (!close(*page)) { return; } }
    activate(keep);
}

void Editor::reopen() {
    if (workspace_.closed.empty()) { return; }
    auto last = std::move(workspace_.closed.back());
    workspace_.closed.pop_back();
    if (!last.modified && !last.path.empty()) { workspace_.open(*this, last.path); return; }
    // Unsaved text comes back as an edit, so closing it asks again.
    auto text = std::exchange(last.document.text, {});
    auto& page = add_page(std::move(last.document), std::move(last.path));
    page.field->replace_selection(text);
}

bool Editor::may_close() {
    for (const auto& page : pages_) {
        if (!page->modified()) { continue; }
        activate(*page);
        const Question unsaved{L"Do you want to save changes to " + page->name() + L"?", {}, L"Save", L"Don't save"};
        const auto answer = workspace_.dialogs.ask(hwnd(), unsaved);
        if (answer == Answer::cancel || (answer == Answer::yes && !save(*page, false))) { return false; }
    }
    return true;
}

// ---- Markdown

void Editor::show_formatted(bool value) {
    if (!active_ || active_->formatted == value) { return; }
    if (value && length_of(document()) > MarkdownView::limit) {
        reading_->set_checked(false);
        workspace_.dialogs.report(hwnd(), L"This document is too long for the formatted view.");
        return;
    }
    active_->formatted = value;
    present();
    if (!value) { focus_element(document()); }
}

// Lays the formatted view over the text of a page that wants it, or takes it away.
void Editor::present() {
    const bool wanted = active_->formatted && workspace_.settings.formatting;
    reading_->set_checked(wanted);
    for (const auto& tool : tools_->children()) { if (tool != reading_) { tool->set_enabled(!wanted); } }
    if (wanted) {
        if (!view_) {
            view_ = std::make_shared<MarkdownView>(theme_, [this](const std::wstring& address) {
                // Only the web. A document must not be able to start a program.
                if (UrlIsW(address.c_str(), URLIS_URL) && (address.starts_with(L"https://") || address.starts_with(L"http://") || address.starts_with(L"mailto:"))) {
                    ShellExecuteW(hwnd(), L"open", address.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
            });
            view_->set_z_index(1);
        }
        hide_bars();
        if (!view_->parent()) { body_->insert(1, view_); }
        arrange();
        view_->show(active_->field->text(), static_cast<float>(workspace_.settings.fontSize) * 96 / 72 * static_cast<float>(zoom_) / 100);
    } else if (view_ && view_->parent()) { body_->remove(*view_); }
    active_->field->set_enabled(!wanted);
    vertical_->set_enabled(!wanted);
    refresh();
}

// ---- Spelling

void Editor::proofread() {
    const bool wanted = active_ && workspace_.settings.spelling && prose(active_->path);
    if (!wanted && !proof_) { return; }
    if (!proof_) { proof_ = std::make_unique<Proofreader>(application(), workspace_.spelling()); }
    proof_->set_autocorrect(workspace_.settings.autocorrect);
    proof_->attach(wanted ? active_->field : nullptr);
}

void Editor::correct(std::wstring_view word) {
    // The menu was open meanwhile. Replace the word only if it is still there.
    if (misspelled_.end <= misspelled_.start || misspelled_.end > static_cast<long>(length_of(document()))) { return; }
    document().select(misspelled_.start, misspelled_.end);
    document().replace_selection(word);
}

// ---- Search

void Editor::show_find(bool replace) {
    if (goTo_->parent()) { body_->remove(*goTo_); }
    const auto selection = document().selection();
    if (const auto length = selection.end - selection.start; length > 0 && length <= 200 && document().focused()) {
        const auto text = text_range(document(), selection.start, selection.end);
        if (text.find(L'\r') == text.npos) { find_->query().set_text(text); }
    }
    if (!replace && find_->replacement().focused()) { focus_element(find_->query()); }
    find_->set_replacing(replace);
    if (!find_->parent()) { body_->add(find_); }
    find_->set_message({});
    arrange();
    focus_element(find_->query());
    find_->query().select(0, -1);
}

void Editor::hide_bars() {
    if (!active_) { return; }
    focus_element(document());
    if (find_->parent()) { body_->remove(*find_); }
    if (goTo_->parent()) { body_->remove(*goTo_); }
}

bool Editor::find(bool forward) {
    const auto query = find_->query().text();
    if (query.empty()) { show_find(find_->replacing()); return false; }
    const auto match = find_match(document(), query, forward, workspace_.settings.find);
    const std::wstring message = !match ? L"No results" : !match->wrapped ? L"" : forward ? L"From the top" : L"From the end";
    find_->set_message(message);
    if (!message.empty()) { announce(automation_provider(), match ? message : L"Cannot find " + query, L"find"); }
    if (!match) { return false; }
    document().select(match->range.start, match->range.end);
    // The card covers the first lines. Bring a match out from under it when there is text above.
    POINTL at{};
    document().send(EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&at), match->range.start);
    if (const float covered = 16 + find_->height() - static_cast<float>(at.y); find_->parent() && covered > 0) {
        vertical_->scroll_to(vertical_->range().position - covered);
    }
    return true;
}

bool Editor::replace() {
    const auto query = find_->query().text();
    if (!selection_matches(document(), query, workspace_.settings.find)) { return find(true); }
    document().replace_selection(find_->replacement().text());
    find(true);
    return true;
}

std::size_t Editor::replace_all() {
    const auto count = replace_matches(document(), find_->query().text(), find_->replacement().text(), workspace_.settings.find);
    const auto message = count ? std::format(L"{} replaced", count) : std::wstring{L"No results"};
    find_->set_message(message);
    announce(automation_provider(), message, L"find");
    return count;
}

bool Editor::go_to(long line) {
    if (line < 1) { return false; }
    auto range = text_object(document(), 0);
    const auto result = range->SetIndex(tomParagraph, line, 0);
    long at{};
    THROW_IF_FAILED(range->GetIndex(tomParagraph, &at));
    if (FAILED(result) || at != line) { return false; }
    THROW_IF_FAILED(range->GetStart(&at));
    document().select(at, at);
    return true;
}

// ---- Commands

MenuEntry Editor::entry(Command command, bool enabled, std::optional<bool> checked) const {
    return {std::wstring{menu_label(command)}, static_cast<unsigned>(command), std::wstring{shortcut_text(command)}, enabled, checked};
}

std::vector<MenuEntry> Editor::menu_entries(std::size_t menu) const {
    auto& field = focused_field();
    const auto selection = field.selection();
    const bool selected = selection.end > selection.start;
    if (menu == 0) {
        MenuEntry recent{.label = L"&Recent", .enabled = !workspace_.recent().empty()};
        for (std::size_t i = 0; i < workspace_.recent().size(); ++i) {
            std::wstring name;
            for (const wchar_t c : workspace_.recent()[i].filename().wstring()) { name += c; if (c == L'&') { name += c; } }
            recent.children.push_back({std::format(L"&{} {}", (i + 1) % 10, name), static_cast<unsigned>(Command::recentFirst) + static_cast<unsigned>(i)});
        }
        recent.children.push_back({});
        recent.children.push_back(entry(Command::clearRecent));
        if (!recent.enabled) { recent.children.clear(); }
        return {entry(Command::newTab), entry(Command::newWindow), entry(Command::open), std::move(recent), entry(Command::save),
            entry(Command::saveAs), entry(Command::saveAll), {}, entry(Command::pageSetup), entry(Command::print), {},
            entry(Command::closeTab), entry(Command::closeWindow), entry(Command::exit)};
    }
    if (menu == 1) {
        const bool query = length_of(find_->query()) != 0, text = length_of(document()) != 0;
        return {entry(Command::undo, field.can_undo()), entry(Command::redo, field.can_redo()), {}, entry(Command::cut, selected),
            entry(Command::copy, selected), entry(Command::paste, IsClipboardFormatAvailable(CF_UNICODETEXT) != FALSE),
            entry(Command::erase, selected), {}, entry(Command::searchWeb, selected), entry(Command::find), entry(Command::findNext, query),
            entry(Command::findPrevious, query), entry(Command::replace), entry(Command::goTo, text), {}, entry(Command::selectAll, text),
            entry(Command::timeDate)};
    }
    MenuEntry zoom{.label = L"&Zoom"};
    zoom.children = {entry(Command::zoomIn, zoom_ < zoomHighest), entry(Command::zoomOut, zoom_ > zoomLowest), entry(Command::zoomReset, zoom_ != 100)};
    MenuEntry markdown{.label = L"&Markdown", .enabled = workspace_.settings.formatting};
    if (markdown.enabled) { markdown.children = {entry(Command::formattedView, true, active_->formatted), entry(Command::syntaxView, true, !active_->formatted)}; }
    return {std::move(zoom), std::move(markdown), entry(Command::statusBar, true, workspace_.settings.statusBar), entry(Command::wordWrap, true, workspace_.settings.wordWrap)};
}

void Editor::open_menu(std::size_t which, bool keyboard) {
    menu_.show(*this, heads_[which]->viewport_bounds(), menuNames[which], menu_entries(which), keyboard);
    if (!menu_.is_open()) { return; }
    openMenu_ = which;
    heads_[which]->set_open(true);
}

void Editor::select_menu_head(std::size_t which) { focus_element(*heads_[which % heads_.size()]); }

void Editor::context_menu(const ContextMenuEvent& e) {
    auto& field = document();
    if (!e.keyboard) {
        // A click outside the selection moves the caret there first, as in every Windows text field.
        POINTL at{std::lround(e.position.x), std::lround(e.position.y)};
        const auto character = static_cast<long>(field.send(EM_CHARFROMPOS, 0, reinterpret_cast<LPARAM>(&at)));
        const auto selection = field.selection();
        if (character >= 0 && (character < selection.start || character >= selection.end)) { field.select(character, character); }
        focus_element(field);
    }
    const auto selection = field.selection();
    const bool selected = selection.end > selection.start;
    std::vector<MenuEntry> entries;
    if (const auto* mark = proof_ ? proof_->at(selection.start) : nullptr) {
        misspelled_ = *mark;
        suggestions_ = workspace_.spelling().suggest(text_range(field, mark->start, mark->end), 5);
        for (std::size_t i = 0; i < suggestions_.size(); ++i) {
            entries.push_back({suggestions_[i], static_cast<unsigned>(Command::suggestionFirst) + static_cast<unsigned>(i)});
        }
        if (entries.empty()) { entries.push_back({.label = L"No suggestions", .enabled = false}); }
        entries.insert(entries.end(), {{}, entry(Command::learnWord), entry(Command::ignoreWord), {}});
    }
    entries.insert(entries.end(), {entry(Command::undo, field.can_undo()), entry(Command::redo, field.can_redo()), {},
        entry(Command::cut, selected), entry(Command::copy, selected), entry(Command::paste, IsClipboardFormatAvailable(CF_UNICODETEXT) != FALSE),
        entry(Command::erase, selected), {}, entry(Command::selectAll, length_of(field) != 0), {}, entry(Command::rightToLeft, true, right_to_left(field))});
    MenuEntry insert{.label = L"&Insert Unicode control character"};
    for (std::size_t i = 0; i < std::size(controls); ++i) {
        insert.children.push_back({controls[i].label, static_cast<unsigned>(Command::controlFirst) + static_cast<unsigned>(i)});
    }
    entries.insert(entries.end(), {std::move(insert), {}, entry(Command::searchWeb, selected)});
    const auto body = body_->viewport_bounds();
    const auto caret = field.caret_bounds();
    const auto at = e.keyboard ? layout::Point{std::clamp(caret.x, 0.f, body.width), std::clamp(caret.y + caret.height, 0.f, body.height)} : e.position;
    menu_.show(*this, {body.x + at.x, body.y + at.y, 0, 0}, L"Edit", std::move(entries), e.keyboard);
}

TextBox& Editor::focused_field() const noexcept {
    // A menu takes the keyboard, so remember which field it was opened from.
    for (auto* field : {&find_->query(), &find_->replacement(), &goTo_->line()}) { if (field->focused()) { return *field; } }
    return document();
}

void Editor::guard(const std::function<void()>& action) {
    try { action(); }
    catch (...) { workspace_.dialogs.report(hwnd(), error_text()); }
}

void Editor::run(Command command) {
    if (!active_) { return; }
    guard([&] {
        auto& field = focused_field();
        auto& find = workspace_.settings.find;
        // Anything that works on the text goes back to it first.
        if ((command >= Command::undo && command <= Command::timeDate) || (command >= Command::body && command <= Command::clearFormat)) { show_formatted(false); }
        if (command >= Command::body && command <= Command::clearFormat) {
            if (!workspace_.settings.formatting) { return; }
            apply_format(document(), static_cast<Format>(static_cast<unsigned>(command) - static_cast<unsigned>(Command::body)));
            if (!document().focused()) { focus_element(document()); }
            return;
        }
        if (command >= Command::controlFirst) {
            const auto index = static_cast<std::size_t>(command) - static_cast<std::size_t>(Command::controlFirst);
            if (index < std::size(controls)) { document().replace_selection({&controls[index].character, 1}); }
            return;
        }
        if (command >= Command::suggestionFirst) {
            const auto index = static_cast<std::size_t>(command) - static_cast<std::size_t>(Command::suggestionFirst);
            if (index < suggestions_.size()) { correct(suggestions_[index]); }
            return;
        }
        if (command >= Command::recentFirst) {
            const auto index = static_cast<std::size_t>(command) - static_cast<std::size_t>(Command::recentFirst);
            if (index < workspace_.recent().size()) { workspace_.open(*this, std::filesystem::path{workspace_.recent()[index]}); }
            return;
        }
        switch (command) {
        case Command::newTab: add_page(); break;
        case Command::newWindow: workspace_.add_window().show(); break;
        case Command::open: {
            const auto choice = workspace_.dialogs.open(hwnd(), page().path.parent_path());
            for (const auto& path : choice.paths) { workspace_.open(*this, path, choice.encoding); }
            break;
        }
        case Command::save: save(page(), false); break;
        case Command::saveAs: save(page(), true); break;
        case Command::saveAll:
            for (std::size_t i = 0; i < pages_.size(); ++i) { if (pages_[i]->modified() && !save(*pages_[i], false)) { break; } }
            break;
        case Command::pageSetup: if (workspace_.dialogs.pageSetup(hwnd(), workspace_.settings.page)) { workspace_.apply(); } break;
        case Command::print: workspace_.print(*this); break;
        case Command::closeTab: close(page()); break;
        case Command::closeWindow: PostMessageW(hwnd(), WM_CLOSE, 0, 0); break;
        case Command::exit: workspace_.exit(); break;
        case Command::clearRecent: workspace_.forget_recent(); break;
        case Command::undo: field.undo(); break;
        case Command::redo: field.redo(); break;
        case Command::cut: field.cut(); break;
        case Command::copy: field.copy(); break;
        case Command::paste: field.paste(); break;
        case Command::erase: if (const auto s = field.selection(); s.end > s.start) { field.replace_selection({}); } break;
        case Command::searchWeb: search_web(); break;
        case Command::find: show_find(false); break;
        case Command::replace: show_find(true); break;
        case Command::findNext: this->find(true); break;
        case Command::findPrevious: this->find(false); break;
        case Command::goTo:
            if (!goTo_->parent()) {
                hide_bars();
                goTo_->line().set_text(std::to_wstring(position().line));
                goTo_->set_message({});
                body_->add(goTo_);
                arrange();
                focus_element(goTo_->line());
                goTo_->line().select(0, -1);
            } else if (go_to(std::wcstol(goTo_->line().text().c_str(), nullptr, 10))) {
                hide_bars();
            } else {
                goTo_->set_message(L"No such line");
                announce(automation_provider(), L"No such line", L"go-to");
            }
            break;
        case Command::selectAll: field.select(0, -1); break;
        case Command::timeDate: document().replace_selection(time_and_date()); break;
        case Command::zoomIn: set_zoom(zoom_ + zoomStep); break;
        case Command::zoomOut: set_zoom(zoom_ - zoomStep); break;
        case Command::zoomReset: set_zoom(100); break;
        case Command::statusBar: workspace_.settings.statusBar = !workspace_.settings.statusBar; workspace_.apply(); break;
        case Command::wordWrap: workspace_.settings.wordWrap = !workspace_.settings.wordWrap; workspace_.apply(); break;
        case Command::nextTab:
        case Command::previousTab: {
            const auto index = static_cast<std::size_t>(std::ranges::find(pages_, active_, [](const auto& p) { return p.get(); }) - pages_.begin());
            activate(*pages_[(index + (command == Command::nextTab ? 1 : pages_.size() - 1)) % pages_.size()]);
            break;
        }
        case Command::reopenTab: reopen(); break;
        case Command::closeOthers: close_others(page(), false); break;
        case Command::closeRight: close_others(page(), true); break;
        case Command::matchCase: find.matchCase = !find.matchCase; find_->set_message({}); break;
        case Command::wholeWord: find.wholeWord = !find.wholeWord; find_->set_message({}); break;
        case Command::wrapAround: find.wrapAround = !find.wrapAround; find_->set_message({}); break;
        case Command::formattedView: show_formatted(true); break;
        case Command::syntaxView: show_formatted(false); break;
        case Command::body: case Command::heading1: case Command::heading2: case Command::heading3: case Command::bullets: case Command::numbers:
        case Command::bold: case Command::italic: case Command::struck: case Command::link: case Command::table: case Command::clearFormat: break;
        case Command::rightToLeft: set_right_to_left(document(), !right_to_left(document())); break;
        case Command::learnWord:
        case Command::ignoreWord: {
            const auto word = text_range(document(), misspelled_.start, misspelled_.end);
            if (command == Command::learnWord) { workspace_.spelling().learn(word); }
            else { workspace_.spelling().ignore(word); }
            if (proof_) { proof_->forget(word); }
            break;
        }
        case Command::none:
        case Command::recentFirst:
        case Command::suggestionFirst:
        case Command::controlFirst: break;
        }
    });
}

std::wstring Editor::time_and_date() {
    wchar_t time[64]{}, date[64]{};
    THROW_LAST_ERROR_IF(!GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, nullptr, nullptr, time, ARRAYSIZE(time)));
    THROW_LAST_ERROR_IF(!GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, nullptr, nullptr, date, ARRAYSIZE(date), nullptr));
    return std::wstring{time} + L" " + date;
}

void Editor::search_web() {
    const auto selection = document().selection();
    const auto text = text_range(document(), selection.start, std::min(selection.end, selection.start + 500));
    if (text.empty()) { return; }
    const auto url = L"https://www.bing.com/search?q=" + std::wstring{winrt::Windows::Foundation::Uri::EscapeComponent(text)};
    ShellExecuteW(hwnd(), L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void Editor::set_zoom(int percent) {
    percent = std::clamp(percent, zoomLowest, zoomHighest);
    if (percent == zoom_) { return; }
    zoom_ = percent;
    for (const auto& page : pages_) { style(*page); }
    arrange();   // A new font size resets the preferred size.
    if (active_->formatted) { present(); }
    refresh();
}

// ---- Status

Editor::Position Editor::position() const {
    auto& field = document();
    const auto selection = field.selection();
    wil::com_ptr<ITextDocument> object;
    THROW_IF_FAILED(field.text_services()->QueryInterface(__uuidof(ITextDocument), object.put_void()));
    wil::com_ptr<ITextSelection> active;
    long state{};
    if (object->GetSelection(active.put()) == S_OK && active) { active->GetFlags(&state); }
    const long caret = state & tomSelStartActive ? selection.start : selection.end;
    auto range = text_object(field, caret);
    long line = 1, start = caret;
    THROW_IF_FAILED(range->GetIndex(tomParagraph, &line));
    THROW_IF_FAILED(range->StartOf(tomParagraph, tomMove, nullptr));
    THROW_IF_FAILED(range->GetStart(&start));
    return {std::max(1L, line), caret - start + 1};
}

void Editor::refresh() {
    if (!active_ || !hwnd()) { return; }
    const auto at = position();
    const auto selection = document().selection();
    const auto length = length_of(document());
    status_[caret]->set_text(std::format(L"Ln {}, Col {}", grouped(static_cast<std::size_t>(at.line)), grouped(static_cast<std::size_t>(at.column))));
    const auto total = grouped(length) + (length == 1 ? L" character" : L" characters");
    status_[characters]->set_text(selection.end > selection.start ? grouped(static_cast<std::size_t>(selection.end - selection.start)) + L" of " + total : total);
    status_[kind]->set_text(is_markdown(active_->path.native()) || active_->formatted ? L"Markdown" : L"Plain text");
    status_[zoomLevel]->set_text(std::format(L"{}%", zoom_));
    status_[ending]->set_text(std::wstring{label(active_->ending)});
    status_[encoding]->set_text(std::wstring{label(active_->encoding)});
}

void Editor::update_title() {
    if (!active_ || !hwnd()) { return; }
    SetWindowTextW(hwnd(), ((active_->tab->modified() ? L"*" : L"") + active_->name() + L" - Composia Editor").c_str());
}

// ---- Input

bool Editor::on_shortcut(const KeyEvent& e) {
    if (!e.down || !active_ || focused_field().composing()) { return false; }
    if (settings_page()) {
        if (e.key == VK_ESCAPE) { show_settings(false); return true; }
        // The document's commands wait behind the page. Tabs and windows still answer.
        const auto command = shortcut(e);
        if (command && *command != Command::newTab && *command != Command::newWindow && *command != Command::open && *command != Command::closeTab &&
            *command != Command::closeWindow && *command != Command::nextTab && *command != Command::previousTab) { return true; }
    }
    if (!e.control && !e.alt) {
        auto& field = focused_field();
        const bool bar = find_->parent() || goTo_->parent();
        if (e.key == VK_ESCAPE && bar) { hide_bars(); return true; }
        if (e.key == VK_RETURN && &field == &find_->query()) { find(!e.shift); return true; }
        if (e.key == VK_RETURN && &field == &find_->replacement()) { replace(); return true; }
        if (e.key == VK_RETURN && &field == &goTo_->line()) { run(Command::goTo); return true; }
        for (std::size_t i = 0; i < heads_.size(); ++i) {
            if (!heads_[i]->focused()) { continue; }
            if (e.key == VK_LEFT || e.key == VK_RIGHT) { select_menu_head(i + (e.key == VK_RIGHT ? 1 : heads_.size() - 1)); return true; }
            if (e.key == VK_DOWN) { open_menu(i, true); return true; }
            if (e.key == VK_ESCAPE) { focus_element(document()); return true; }
        }
    }
    if (e.control && !e.alt && !e.shift && e.key >= '1' && e.key <= '9') {
        // Ctrl+9 is the last tab, however many there are.
        const auto index = e.key == '9' ? pages_.size() - 1 : static_cast<std::size_t>(e.key - '1');
        if (index < pages_.size()) { activate(*pages_[index]); }
        return true;
    }
    if (const auto command = shortcut(e)) { run(*command); return true; }
    return false;
}

std::optional<LRESULT> Editor::on_message(UINT message, WPARAM w, LPARAM l) {
    switch (message) {
    case WM_GETMINMAXINFO: {
        const int dots = static_cast<int>(hwnd() ? dpi() : GetDpiForSystem());
        reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {MulDiv(460, dots, 96), MulDiv(280, dots, 96)};
        return 0;
    }
    case WM_SYSCOMMAND:
        // Alt alone, F10 and Alt with a letter reach the menu row. Alt+Space stays the window's menu.
        if ((w & 0xFFF0) != SC_KEYMENU || l == VK_SPACE || !active_ || settings_page()) { break; }
        if (!l) { select_menu_head(0); return 0; }
        for (std::size_t i = 0; i < heads_.size(); ++i) {
            if (std::towupper(static_cast<wint_t>(l)) == static_cast<wint_t>(menuNames[i][0])) { open_menu(i, true); return 0; }
        }
        break;
    case WM_MOUSEWHEEL:
        if (LOWORD(w) & MK_CONTROL) {
            set_zoom(zoom_ + (GET_WHEEL_DELTA_WPARAM(w) > 0 ? zoomStep : -zoomStep));
            return 0;
        }
        break;
    case WM_COPYDATA: {
        // A second start of the program. Answer it before any dialog can open.
        const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(l);
        if (!data || data->dwData != handOver || !data->lpData) { break; }
        const std::wstring_view list{static_cast<const wchar_t*>(data->lpData), data->cbData / sizeof(wchar_t)};
        workspace_.receive(std::wstring{list});
        return TRUE;
    }
    case WM_EXITSIZEMOVE: workspace_.touch(); break;
    case WM_DROPFILES: {
        const auto drop = reinterpret_cast<HDROP>(w);
        const auto finish = wil::scope_exit([&] { DragFinish(drop); });
        for (UINT i = 0, count = DragQueryFileW(drop, UINT_MAX, nullptr, 0); i < count; ++i) {
            std::wstring path(DragQueryFileW(drop, i, nullptr, 0), L'\0');
            DragQueryFileW(drop, i, path.data(), static_cast<UINT>(path.size()) + 1);
            guard([&] { workspace_.open(*this, path); });
        }
        return 0;
    }
    case WM_CLOSE: {
        if (closing_) { break; }
        bool ready{};
        guard([&] { ready = workspace_.may_close(*this); });
        if (!ready) { return 0; }
        break;
    }
    default: break;
    }
    return ElementWindow::on_message(message, w, l);
}
}
