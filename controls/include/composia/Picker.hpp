#pragma once
#include <composia/List.hpp>
#include <composia/Lifetime.hpp>
#include <composia/PopupWindow.hpp>
#include <cstdint>

namespace composia::controls {

class Picker;
// Wrap the window content once. Open popups share its surface, focus and automation tree.
class PopupHost final : public Element {
public:
    explicit PopupHost(std::shared_ptr<Element> content);
    ~PopupHost() override;
    void dismiss();
private:
    friend class Picker;
    void present(Picker&);
    void on_layout_updated() override;
    std::weak_ptr<Picker> anchor_;
    std::shared_ptr<Element> layer_;
};

// A dropdown or a menu: a trigger and a list in a popup. Under a PopupHost the list shows in the
// host's layer, inside the window; without one it shows in a PopupWindow of its own, which
// can reach past the window's edges. Either way the trigger keeps
// the keyboard and drives the list.
class Picker : public Pressable {
public:
    // Changing the presentation dismisses any open preview. By default the list
    // opens below the trigger, as wide as it.
    struct PopupPresentation {
        float minimumRowHeight{}; // Applies to the default height only. Items::height wins.
        float padding{};          // Extra space around the list in DIPs.
        bool alignSelection{};    // Center the opening row on the trigger where space permits.
        std::function<void(ScopedSurfaceDraw&, layout::Size)> paintHost{};
        std::function<void(PopupWindow&)> prepareWindow{};
        float verticalPadding{};  // More of that space above the first row and below the last.
    };
    void set_popup_presentation(PopupPresentation);
    ~Picker() override;
    void set_name(std::wstring) override;
    bool open();
    void close();
    [[nodiscard]] bool expanded() const noexcept;
    [[nodiscard]] List::Index selected() const noexcept { return selected_; }
    [[nodiscard]] std::wstring_view selected_text() const noexcept { return selectedText_; }
    void set_selected(List::Index);
    void set_items(Items);
    [[nodiscard]] const List& popup() const noexcept { return *list_; }
    // The popup window the list shows in without a PopupHost; null until it first shows there.
    [[nodiscard]] PopupWindow* popup_window() const noexcept { return window_.get(); }
    void set_row_renderer(List::RowRenderer renderer, List::RowRenderer overlay = {}) {
        list_->set_row_renderer(std::move(renderer), std::move(overlay));
    }
    void set_popup_renderer(Renderer renderer) { list_->set_renderer(std::move(renderer)); }
    // Overrides the tokens for the popup list and its PopupWindow frame/background/dark mode.
    // Calling this while a PopupWindow exists also reapplies an opaque background from the tokens.
    void set_popup_tokens(std::optional<StyleTokens> tokens);
    // A dropdown's value changed, or a menu's row was chosen, the same row again included.
    Connection on_selection(std::function<void(List::Index)> f) { return changed_.connect(std::move(f)); }
protected:
    Picker(std::wstring name, Items, bool menu, float rowHeight, std::optional<float> maxPopupHeight);
private:
    friend class PopupHost;
    PopupHost* host() const noexcept;
    void set_expanded(bool);
    // Takes a row as the value and raises on_selection, when the row changes or `always`.
    void commit(List::Index, bool always = false);
    void activate() override;
    bool on_key(const KeyEvent&) override;
    bool on_pointer(const PointerEvent&) override;
    bool on_text_input(std::wstring_view) override;
    void on_focus_changed(bool) override;
    void on_detaching() noexcept override;
    void on_layout_updated() override;
    bool open_window(ElementWindow& owner);
    [[nodiscard]] float popup_height() const noexcept;
    float prepare_list(layout::Size, bool align);
    void window_closed() noexcept;
    // Lets the popup window go after the current message, as one of its handlers may be running.
    void release_window() noexcept;
    std::shared_ptr<List> list_;
    std::unique_ptr<PopupWindow> window_;
    std::shared_ptr<StyleScope> scope_;   // The list's tokens inside the popup window.
    Connection windowClosed_;
    RECT anchor_{};
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    bool ignoreActivation_{};
    List::Index selected_;
    std::wstring selectedText_;
    std::shared_ptr<const PopupPresentation> presentation_;
    float rowHeight_;
    std::optional<float> maxHeight_;
    bool menu_, preview_{};
    Signal<List::Index> changed_;
    Connection selection_, activation_;
};
// A menu of commands in a popup window that takes the keyboard: at a point for a context menu
// request, or below the button that opens it. A request from the keyboard makes the first enabled
// command current; one from the pointer leaves no row current, as Windows' menus do. Choosing a
// row closes the menu unless Items::staysOpen returns true for it, raises on_activate, then runs
// the row's command. Keep it and show it again; it must not be destroyed from its own handlers
// except through Application::retire, which ~ContextMenu uses.
class ContextMenu {
public:
    ContextMenu(std::wstring name, Items, float rowHeight = 32, float maxHeight = 384, float width = 200);
    ~ContextMenu();
    ContextMenu(const ContextMenu&) = delete;
    ContextMenu& operator=(const ContextMenu&) = delete;
    // At a point in the owner's viewport, in DIPs.
    bool show(ElementWindow& owner, layout::Point viewport);
    // Where a context menu request on `source` asks: its position in the source, which for the
    // keyboard is the focused element's lower-left corner.
    bool show(ElementWindow& owner, const Element& source, const ContextMenuEvent& request);
    // Below the visible part of an element, such as a button, above it when there is more room
    // there, or beside it when the menu is too high for both. A press on the element closes the menu
    // and reaches nothing, so the button does not open it again on release. It counts as a request
    // from the keyboard while the owner shows the focus.
    // False if nothing of the element is visible in the owner as of its last layout.
    bool show_below(ElementWindow& owner, const Element& anchor);
    // Also ends a showing that a handler calls it from.
    void close();
    [[nodiscard]] bool is_open() const noexcept { return window_ && window_->is_open(); }
    void set_items(Items items) { list_->set_items(std::move(items)); }
    [[nodiscard]] const List& list() const noexcept { return *list_; }
    void set_row_renderer(List::RowRenderer renderer, List::RowRenderer overlay = {}) {
        list_->set_row_renderer(std::move(renderer), std::move(overlay));
    }
    void set_tokens(std::optional<StyleTokens>);
    void set_width(float width);
    // What the rows need for their text, in DIPs: the width of the menu and the height of a row. It
    // is asked each time the menu shows, with the items it shows, and cannot replace those. The
    // menu becomes no smaller than its own width and row height, and scrolls beyond maxHeight or
    // the screen. Separators and Items::height keep their heights. A look sets it, as it knows what
    // it draws beside a label.
    using Measure = std::function<layout::Size(const List&)>;
    void set_measure(Measure measure) { measure_ = std::move(measure); }
    // Space above the first row and below the last in DIPs, beyond maxHeight. The next show uses it.
    void set_vertical_padding(float padding);
    [[nodiscard]] PopupWindow* popup_window() const noexcept { return window_.get(); }
    // After the menu closed (or in place when Items::staysOpen returns true), before the chosen
    // row's command runs.
    Connection on_activate(std::function<void(std::size_t)> f) { return activated_.connect(std::move(f)); }
    Connection on_closed(std::function<void(PopupWindow::CloseReason)> f) { return closed_.connect(std::move(f)); }
private:
    bool show_at(ElementWindow& owner, layout::Point viewport, bool keyboard);
    bool present(ElementWindow& owner, bool keyboard, const std::function<bool(PopupWindow&, layout::Size)>& place);
    void release() noexcept;
    std::shared_ptr<List> list_;
    std::shared_ptr<StyleScope> scope_;
    std::unique_ptr<PopupWindow> window_;
    std::optional<StyleTokens> tokens_;
    Measure measure_;
    float rowHeight_, maxHeight_, width_, padding_{};
    std::uint64_t showing_{};
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    Signal<std::size_t> activated_;
    Signal<PopupWindow::CloseReason> closed_;
    Connection activation_, windowClosed_;
};

// Suggestions for a single-line editor. Keep the owner window alive while using the
// controller. Answer a query on the UI thread, now or later. A late answer is ignored.
class AutoSuggest final {
public:
    using Reply = std::function<void(std::vector<std::wstring>)>;
    using Query = std::function<void(std::wstring, Reply)>;
    AutoSuggest(ElementWindow& owner, std::shared_ptr<TextBox> editor, Query,
                float rowHeight = 32, float maxPopupHeight = 192);
    ~AutoSuggest();
    AutoSuggest(const AutoSuggest&) = delete;
    AutoSuggest& operator=(const AutoSuggest&) = delete;
    void close();
    [[nodiscard]] bool expanded() const noexcept { return window_ && window_->is_open(); }
    [[nodiscard]] const List& popup() const noexcept { return *list_; }
    [[nodiscard]] PopupWindow* popup_window() const noexcept { return window_.get(); }
    void set_row_renderer(List::RowRenderer renderer, List::RowRenderer overlay = {}) {
        list_->set_row_renderer(std::move(renderer), std::move(overlay));
    }
    void set_tokens(std::optional<StyleTokens>);
    // Space above the first row and below the last in DIPs, beyond maxPopupHeight. The next answer uses it.
    void set_vertical_padding(float padding);
    // After the suggestion replaces the text. The editor keeps focus and undo history.
    Connection on_accept(std::function<void(std::size_t)> f) { return accepted_.connect(std::move(f)); }
private:
    void changed();
    void present(std::vector<std::wstring>);
    void link_popup(bool);
    bool key(const KeyEvent&);
    void accept(std::size_t);
    [[nodiscard]] bool editing() const;
    ElementWindow& owner_;
    std::shared_ptr<TextBox> editor_;
    Query query_;
    std::shared_ptr<List> list_;
    std::shared_ptr<Element> frame_;   // Around the list in the popup.
    std::unique_ptr<PopupWindow> window_;
    float maxHeight_, padding_{};
    std::wstring text_;
    std::size_t generation_{};
    Lifetime lifetime_;
    Signal<std::size_t> accepted_;
    Connection textChanged_, focus_, keys_, activation_, closed_;
};

class Dropdown final : public Picker {
public:
    // An omitted limit leaves room for six default rows when a look makes them taller.
    Dropdown(std::wstring name, Items items, float rowHeight = 32, std::optional<float> maxPopupHeight = {})
        : Picker(std::move(name), std::move(items), false, rowHeight, maxPopupHeight) {}
};
class Menu final : public Picker {
public:
    Menu(std::wstring name, Items items, float rowHeight = 32, float maxPopupHeight = 192)
        : Picker(std::move(name), std::move(items), true, rowHeight, maxPopupHeight) {}
};

} // namespace composia::controls
