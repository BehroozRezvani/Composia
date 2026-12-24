#pragma once

#include "Commands.hpp"
#include "MarkdownView.hpp"
#include "Menu.hpp"
#include "SettingsPage.hpp"
#include "TitleBar.hpp"
#include "Workspace.hpp"
#include <composia/ElementWindow.hpp>
#include <composia/TextBox.hpp>
#include <array>
#include <optional>

namespace editor {

// An open document. The text box keeps its undo history, selection and scroll position while
// another tab shows, and takes them along to another window.
struct Page {
    std::shared_ptr<composia::TextBox> field;
    std::shared_ptr<Tab> tab;
    std::filesystem::path path;       // Empty for a document never saved.
    Encoding encoding{Encoding::utf8};
    LineEnding ending{LineEnding::crlf};
    std::filesystem::file_time_type written{};  // When the file last matched the document.
    std::size_t savedLength{}, savedHash{};      // The text then, to notice an undo back to it.
    bool formatted{};                 // Shown as formatted Markdown.
    unsigned id{};                    // Names the unsaved text in the session.
    bool stale{true};                 // The session's copy of the text is older.
    composia::Connection changed, moved;

    [[nodiscard]] bool modified() const;
    void mark_saved(std::wstring_view text);
    // The file's name, or the start of the text of a document never saved.
    [[nodiscard]] std::wstring name() const;
};

class Editor final : public composia::ElementWindow {
public:
    // WM_COPYDATA's tag for paths from a second start, separated by NUL.
    static constexpr ULONG_PTR handOver = 0x436F4564;
    static constexpr const wchar_t* mark = L"Composia.Editor";   // A property of every window.
    // Counted in paragraphs, as Notepad does, whether or not they wrap.
    struct Position {
        long line{1}, column{1};
    };

    explicit Editor(Workspace&);
    ~Editor() override;

    [[nodiscard]] std::span<const std::unique_ptr<Page>> pages() const noexcept { return pages_; }
    [[nodiscard]] Page& page() const noexcept { return *active_; }
    [[nodiscard]] composia::TextBox& document() const noexcept { return *active_->field; }
    Page& add_page(Document = {}, std::filesystem::path = {});
    void restore_page(const SavedTab&, Document);
    void activate(Page&);
    // Moves a page between windows. Taking the last one closes the window.
    [[nodiscard]] std::unique_ptr<Page> take(Page&);
    void adopt(std::unique_ptr<Page>, std::size_t index);

    void load(const std::filesystem::path&, std::optional<Encoding> = {});
    bool save(Page&, bool choosePath);
    bool close(Page&);
    // True once no page has unsaved work the user wants to keep.
    [[nodiscard]] bool may_close();

    void run(Command);
    [[nodiscard]] std::vector<MenuEntry> menu_entries(std::size_t menu) const;
    [[nodiscard]] Menu& menu() noexcept { return menu_; }
    void open_menu(std::size_t which, bool keyboard);

    void show_find(bool replace);
    [[nodiscard]] FindBar* find_bar() const noexcept { return find_->collapsed() ? nullptr : find_.get(); }
    [[nodiscard]] GoToBar* go_to_bar() const noexcept { return goTo_->collapsed() ? nullptr : goTo_.get(); }
    bool find(bool forward);
    bool replace();
    std::size_t replace_all();
    bool go_to(long line);

    void show_settings(bool);
    [[nodiscard]] SettingsPage* settings_page() const noexcept { return page_ && !page_->collapsed() ? page_.get() : nullptr; }

    [[nodiscard]] int zoom() const noexcept { return zoom_; }
    void set_zoom(int percent);
    // Shows the active page as formatted Markdown, which reads but does not edit, or as text.
    void show_formatted(bool);
    [[nodiscard]] const MarkdownView* formatted_view() const noexcept { return view_ && !view_->collapsed() ? view_.get() : nullptr; }
    [[nodiscard]] const Proofreader* proof() const noexcept { return proof_.get(); }
    [[nodiscard]] Position position() const;
    [[nodiscard]] const Caption& status(std::size_t field) const noexcept { return *status_[field]; }
    [[nodiscard]] TitleBar& title_bar() noexcept { return *titleBar_; }
    void apply_settings();

private:
    class Body;
    class MenuHead;
    enum StatusField : std::size_t { caret, characters, kind, zoomLevel, ending, encoding };

    Editor(Workspace&, std::shared_ptr<ui::StyleScope> root);
    void build();
    void arrange();
    void style(Page&);
    void watch(Page&);
    void refresh();
    void update_title();
    void hide_bars();
    void reload(Page&, Document, const std::filesystem::path&);
    void close_others(Page& keep, bool onlyRight);
    void reopen();
    [[nodiscard]] static std::wstring time_and_date();
    void search_web();
    void select_menu_head(std::size_t);
    void context_menu(const composia::ContextMenuEvent&);
    void proofread();
    void build_tools();
    void present();
    void correct(std::wstring_view word);
    [[nodiscard]] composia::TextBox& focused_field() const noexcept;
    [[nodiscard]] MenuEntry entry(Command, bool enabled = true, std::optional<bool> checked = {}) const;
    void guard(const std::function<void()>&);
    bool on_shortcut(const composia::KeyEvent&);
    void on_resize() override;
    void on_appearance_changed() override;
    std::optional<LRESULT> on_message(UINT, WPARAM, LPARAM) override;

    Workspace& workspace_;
    Theme theme_;
    std::shared_ptr<ui::StyleScope> root_;
    std::shared_ptr<TitleBar> titleBar_;
    std::shared_ptr<Panel> menuRow_, statusBar_;
    std::array<std::shared_ptr<MenuHead>, 3> heads_;
    std::shared_ptr<ui::Button> gear_;
    std::shared_ptr<composia::Element> tools_;       // The formatting toolbar.
    std::shared_ptr<ui::Toggle> reading_;
    std::shared_ptr<MarkdownView> view_;   // Made when first shown.
    std::shared_ptr<SettingsPage> page_;   // Made when first shown.
    std::shared_ptr<Body> body_;
    std::shared_ptr<Scrollbar> vertical_, horizontal_;
    std::shared_ptr<FindBar> find_;
    std::shared_ptr<GoToBar> goTo_;
    std::array<std::shared_ptr<Caption>, 6> status_;
    Menu menu_{theme_};               // Below the menu row, and at the pointer.
    std::optional<std::size_t> openMenu_;
    std::vector<std::unique_ptr<Page>> pages_;
    Page* active_{};
    std::unique_ptr<Proofreader> proof_;   // Made for the first page that is checked.
    Misspelling misspelled_;               // The word the context menu is about.
    std::vector<std::wstring> suggestions_;
    int zoom_{100};
    bool closing_{};
    composia::Connection keys_, destroyed_, readingChanged_;
};
}
