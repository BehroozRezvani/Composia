#pragma once
#include <composia/Appearance.hpp>
#include <composia/ElementAccessibility.hpp>
#include <composia/PopupWindow.hpp>
#include <composia/TextBox.hpp>
#include <algorithm>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <utility>

namespace composia {
class HostedVisual;
}

namespace composia::controls {

// UI-thread state. Each observer receives the value of that particular change, even on reentry.
template<class T> class Observable {
public:
    explicit Observable(T initial = {}) : value_(std::move(initial)) {}
    Observable(const Observable&) = delete;
    Observable& operator=(const Observable&) = delete;
    [[nodiscard]] const T& get() const noexcept { return value_; }
    void set(T next) {
        if (value_ == next) { return; }
        value_ = next;
        changed_.emit(next);
    }
    Connection on_change(std::function<void(const T&)> f) { return changed_.connect(std::move(f)); }
private:
    T value_;
    Signal<const T&> changed_;
};

class Command {
public:
    explicit Command(std::function<void()>);
    Observable<bool> enabled{true};
    bool execute() const;
private:
    std::function<void()> execute_;
};

// focusVisible: focused while the window shows keyboard focus (Window::focus_visible), when a
// renderer draws its focus ring.
// selected is a control's toggle state or a selection; checked is only the toggle state, for a
// list row that is both, such as a checked menu item that is highlighted.
struct State { bool hovered{}, pressed{}, focused{}, disabled{}, selected{}, focusVisible{}, checked{}; };
// The colors and metrics a renderer draws with. Colors are 0xRRGGBB.
struct StyleTokens {
    std::uint32_t foreground{0x202020}, background{0xffffff}, accent{0x0067c0};
    float padding{6}, radius{4};
    std::uint32_t accentForeground{0xffffff};         // Text and glyphs on the accent.
    std::uint32_t hover{0xf0f0f0}, pressed{0xe4e4e4}; // Backgrounds under the pointer and while pressed.
    std::uint32_t border{0x8a8a8a}, focus{0x000000};  // Outlines, and the keyboard focus ring.
    std::uint32_t disabled{0x9e9e9e};                 // Text and glyphs of a disabled control.
    float fontSize{14};                               // DIPs.
    bool operator==(const StyleTokens&) const = default;

    // A starting point for an application that follows the system appearance: light or dark
    // neutrals around its accent, or under high contrast the theme's own colors, with the font
    // size scaled by the text size setting. Controls use it only when the application passes it.
    [[nodiscard]] static StyleTokens from(const Appearance&);
};

// Gives the controls inside it that have no tokens of their own the same tokens, such as an
// application's theme. A scope without tokens passes on what it inherits.
class StyleScope : public Element {
public:
    explicit StyleScope(std::optional<StyleTokens> tokens = std::nullopt, ElementLayout layout = {});
    void set_tokens(std::optional<StyleTokens>);
    [[nodiscard]] const std::optional<StyleTokens>& tokens() const noexcept { return tokens_; }
private:
    std::optional<StyleTokens> tokens_;
};

using TextBox = composia::TextBox;
[[nodiscard]] State state_of(const TextBox&);

// A control draws only through its renderer, which receives its tokens: its own, else those of
// the nearest ancestor control or StyleScope that has some, else StyleTokens{}.
class Control : public Element {
public:
    using Renderer = std::function<void(ScopedSurfaceDraw&, const Control&, State, const StyleTokens&)>;
    void set_renderer(Renderer);
    // nullopt inherits tokens again.
    void set_tokens(std::optional<StyleTokens>);
    [[nodiscard]] StyleTokens tokens() const;
    [[nodiscard]] const std::optional<StyleTokens>& own_tokens() const noexcept { return tokens_; }
    [[nodiscard]] virtual State state() const;
    [[nodiscard]] std::wstring_view name() const noexcept;
    // A context menu request on the control or inside it. While a callback is connected, the
    // control handles the request, so it goes no further up.
    Connection on_context_requested(std::function<void(const ContextMenuEvent&)> f) { return contextMenu_.connect(std::move(f)); }
protected:
    Control(std::wstring name, long role, ElementLayout = {});
    bool on_context_menu(const ContextMenuEvent&) override;
    void paint(ScopedSurfaceDraw&) override;
    void on_hover_changed(bool) override { invalidate(); }
    void on_capture_lost() noexcept override;
    void on_focus_changed(bool) override;
    void set_pressed(bool);
private:
    bool pressed_{};
    Renderer renderer_;
    std::optional<StyleTokens> tokens_;
    Signal<const ContextMenuEvent&> contextMenu_;
};

class Pressable : public Control {
protected:
    using Control::Control;
    virtual void activate() = 0;
    bool on_pointer(const PointerEvent&) override;
    bool on_key(const KeyEvent&) override;
    void on_capture_lost() noexcept override;
    void on_hover_changed(bool) override;
private:
    bool pointerArmed_{};
};

class Button final : public Pressable {
public:
    Button(std::wstring name, std::shared_ptr<Command>);
    Button(std::wstring name, std::function<void()>);
private:
    void activate() override;
    std::shared_ptr<Command> command_;
    Connection availability_;
};

class Toggle final : public Pressable {
public:
    explicit Toggle(std::wstring name, bool checked = false);
    [[nodiscard]] bool checked() const noexcept;
    void set_checked(bool);
    Connection on_change(std::function<void(bool)> f) { return changed_.connect(std::move(f)); }
private:
    void activate() override;
    Signal<bool> changed_;
};

class Slider final : public Control {
public:
    Slider(std::wstring name, double minimum, double maximum, double value,
           double smallChange = 1, double largeChange = 10, layout::Axis = layout::Axis::horizontal);
    [[nodiscard]] double value() const noexcept;
    void set_value(double);
    [[nodiscard]] layout::Axis axis() const noexcept { return axis_; }
    Connection on_change(std::function<void(double)> f) { return changed_.connect(std::move(f)); }
private:
    bool on_pointer(const PointerEvent&) override;
    layout::Axis axis_;
    Signal<double> changed_;
};

// Scrolls its content on one axis. While the content overflows, a scrollbar lies over its far
// edge: it widens under the pointer, its thumb can be dragged, and a press on its track pages
// towards the press. A scrollbar renderer draws it; without one it is a thin bar in the
// foreground color.
class ScrollView : public Control {
public:
    // The scrollbar as its renderer draws it, in the view's local DIPs: the track and the thumb
    // at the current thickness, wider while hovered or dragged.
    struct Scrollbar {
        layout::Rect track{}, thumb{};
        bool hovered{}, dragging{};
    };
    using ScrollbarRenderer = std::function<void(ScopedSurfaceDraw&, const ScrollView&, const Scrollbar&, const StyleTokens&)>;

    // Where the view is scrolled to, how far it can scroll, and how long its viewport is, in DIPs.
    struct ScrollPosition {
        float offset{}, limit{}, viewport{};
        bool operator==(const ScrollPosition&) const = default;
    };

    explicit ScrollView(std::wstring name, layout::Axis = layout::Axis::vertical, float viewportLength = 160);
    void set_content(std::shared_ptr<Element>);
    // After layout settles a new offset, limit or viewport length: from the wheel, the keys, the
    // scrollbar, UI Automation, set_scroll_offset, or content or a view that changed size. A
    // handler may scroll again, which raises it once more.
    Connection on_scroll(std::function<void(const ScrollPosition&)> f) { return scrolled_.connect(std::move(f)); }
    // An empty renderer restores the thin bar.
    void set_scrollbar_renderer(ScrollbarRenderer);
    // Hides or shows the scrollbar; scrolling by wheel, keyboard and automation is unaffected.
    void set_scrollbar(bool visible);
    [[nodiscard]] bool scrollbar() const noexcept { return scrollbar_; }
protected:
    bool on_key(const KeyEvent&) override;
    bool on_pointer(const PointerEvent&) override;
    void on_hover_changed(bool) override;
    void on_layout_updated() override;
    void on_capture_lost() noexcept override;
    void paint_over(ScopedSurfaceDraw&) override;
    [[nodiscard]] bool claims_pointer(layout::Point) const override;
    // Breadth claimed by the scrollbar for pointer input while it is present.
    [[nodiscard]] float scrollbar_gutter() const;
private:
    struct Thumb { float start, length, track; };
    [[nodiscard]] std::optional<Thumb> thumb() const;
    void set_bar_hovered(bool);
    ScrollbarRenderer scrollbarRenderer_;
    layout::Axis axis_;
    bool scrollbar_{true}, barHovered_{}, dragging_{};
    float grab_{};
    ScrollPosition last_{};
    Signal<const ScrollPosition&> scrolled_;
};

// Queries that construct a row (its label, content, command and metadata) must
// leave the list and its backing model intact until construction finishes.
struct Items {
    std::size_t count{};
    std::function<std::wstring(std::size_t)> label;
    std::function<std::shared_ptr<Command>(std::size_t)> command{};
    // Optional indexed, case-insensitive search from start, wrapping at the end.
    std::function<std::optional<std::size_t>(std::wstring_view prefix, std::size_t start)> findPrefix{};
    // Optional height of each row in DIPs, positive and finite. Without it, every row takes the
    // list's row height. The list reads every height when the items are set.
    std::function<float(std::size_t)> height{};
    // Optional: whether a row can be selected. A row that cannot, such as a heading, can still be
    // the current row, where the keyboard acts, but is never selected.
    std::function<bool(std::size_t)> selectable{};
    // Optional depth of each row in a tree, from 0 for the top level, with each row's children
    // after it. A list with levels or expansion states is a tree.
    std::function<std::size_t(std::size_t)> level{};
    // Optional: whether a row's children show (true), are folded away (false), or it has none.
    std::function<std::optional<bool>(std::size_t)> expanded{};
    // Optional elements over a row, made each time the row is realized and filling it: controls
    // inside a row, such as a button. They draw above the row renderer and take pointer input
    // before the row; what they leave goes on to the row.
    std::function<std::shared_ptr<Element>(std::size_t)> content{};
    // Optional: whether a row is a separator, a line between groups of rows. It is never selected,
    // current or chosen: the keyboard, type-ahead and the pointer pass it by. UI Automation sees a
    // Separator, which is not content. Without `height` it is List::separatorHeight tall. The list
    // reads every row's flag when the items are set.
    std::function<bool(std::size_t)> separator{};
    // Optional check state of each row, or nullopt for a row that cannot be checked. A checked
    // row is UI Automation's Toggle, which chooses the row, and renderers get State::checked.
    // The owner keeps the state: it flips it when the row is chosen, and the list reads it again
    // after each choice (or at refresh).
    std::function<std::optional<bool>(std::size_t)> checked{};
    // Optional shortcut of each row, such as L"Ctrl+R": UI Automation's AcceleratorKey. A row
    // renderer draws it, conventionally at the right, from items().accelerator.
    std::function<std::wstring(std::size_t)> accelerator{};
    // Optional: whether choosing a row in a menu or dropdown leaves the popup open, as an option
    // that toggles in place does. A list closes nothing itself.
    std::function<bool(std::size_t)> staysOpen{};
    static Items strings(std::vector<std::wstring>);
};

// What a list is to UI Automation: a List of ListItems (a Tree of TreeItems when its items have
// levels or expansion states), or a Menu of MenuItems, as in a popup menu the application shows.
enum class ListRole { list, menu };
enum class ListSelection { single, multiple };

class List final : public ScrollView {
public:
    using Index = std::optional<std::size_t>;
    struct RowRange {
        std::size_t first{}, end{}; // Includes first, excludes end.
        bool operator==(const RowRange&) const = default;
    };
    using RowRenderer = std::function<void(ScopedSurfaceDraw&, std::size_t, std::wstring_view,
                                            layout::Size, State, const StyleTokens&)>;
    using SeparatorRenderer = std::function<void(ScopedSurfaceDraw&, std::size_t, layout::Size, const StyleTokens&)>;
    static constexpr float separatorHeight = 9;
    List(std::wstring name, Items, float rowHeight = 32, float viewportHeight = 160, ListRole = ListRole::list,
         ListSelection = ListSelection::single);
    ~List() override;
    [[nodiscard]] ListRole role() const noexcept { return menu_ ? ListRole::menu : ListRole::list; }
    // New rows: the selection, the current row and the scroll position start over.
    void set_items(Items);
    // New rows for the same view, as when a tree row opens: the scroll position stays where it
    // can, the given row is selected (or none), and the keyboard rests on `current` if given,
    // else on the selected row. Raises no selection change; the rows are realized again.
    void replace_items(Items, Index selected, Index current = std::nullopt);
    // Restore a multiple selection, the independent keyboard row, and the origin of Shift
    // ranges together when the owner has mapped them into a replacement model.
    void replace_items(Items, std::vector<std::size_t> selected, Index current, Index anchor);
    [[nodiscard]] Index selection_anchor() const noexcept { return anchor_; }
    // Reveal or close a consecutive range of live rows from its top edge. Rows underneath move
    // with it. Calling again on the same range reverses from the last displayed extent. The
    // callback runs on the UI thread after each change (true at the destination). On closing,
    // the owner can remove the hidden rows there. Replacing the items cancels the transition.
    void animate_rows(RowRange, bool open, std::chrono::milliseconds, std::function<void(bool finished)>);
    // Cancel the callback and restore the full extent.
    void end_row_animation();
    void set_row_renderer(RowRenderer);
    // Keep rows and their child controls outside the scrollbar's pointer area while it is visible.
    // By default the scrollbar overlays full-width rows.
    void set_reserve_scrollbar_gutter(bool);
    // Draws separator rows; an empty renderer restores the default, a line in the border color
    // across the middle, inset by the padding.
    void set_separator_renderer(SeparatorRenderer);
    [[nodiscard]] const Items& items() const noexcept { return items_; }
    [[nodiscard]] Index selected() const noexcept { return selection_.empty() ? Index{} : selection_.front(); }
    // In row order. The view lasts until the selection or the items change.
    [[nodiscard]] std::span<const std::size_t> selected_rows() const noexcept { return selection_; }
    // The row the keyboard acts on. In a multiple-selection list it moves independently with Ctrl.
    [[nodiscard]] Index current() const noexcept { return current_; }
    // False for a row that cannot be selected.
    bool select(Index);
    // Select exclusively, add or remove, with the same rules as UI Automation.
    bool select(std::size_t, SelectionAction);
    // Moves to a row as the arrow keys do: selects it, or makes a row that cannot be selected the
    // current one, and reveals it.
    bool go_to(std::size_t);
    void reveal(std::size_t);
    // The row at a point in the list's own DIPs, as its pointer and context menu events give
    // them, or nullopt.
    [[nodiscard]] Index index_at(layout::Point) const noexcept;
    // Reads a realized row's label, check state and accelerator again and repaints it, for a change that keeps
    // its height, such as a count, or a look the renderer gives it, such as a drop target.
    void refresh(std::size_t);
    // Read Items::height again for just this range. Returns true if any height changed,
    // cancelling row animation and keeping the first visible row and its offset where possible.
    // Invalid heights leave the list unchanged. Use refresh for changes to labels or state.
    bool refresh_heights(RowRange);
    // Lays Composition content over all the rows, in their coordinates: it scrolls with them and
    // spans the whole list, for decorations across rows, such as an indicator that glides from
    // row to row. Null removes it.
    void set_overlay(std::shared_ptr<HostedVisual>);
    // Where a row is in the overlay's coordinates, realized or not.
    [[nodiscard]] layout::Rect row_bounds(std::size_t) const;
    bool navigate(const KeyEvent&);
    bool type_ahead(std::wstring_view);
    // Activates the current row: the selected one, unless the keyboard rests on a row that
    // cannot be selected.
    bool activate_selected();
    [[nodiscard]] std::size_t realized_count() const noexcept;
    // The rows at least partly visible at the last layout. An empty viewport gives {0, 0}.
    [[nodiscard]] RowRange visible_rows() const noexcept { return visible_; }
    Connection on_visible_rows_changed(std::function<void(RowRange)> f) { return visibleChanged_.connect(std::move(f)); }
    Connection on_selection(std::function<void(Index)> f) { return changed_.connect(std::move(f)); }
    Connection on_activate(std::function<void(std::size_t)> f) { return activated_.connect(std::move(f)); }
    // A left press on a selectable row crossed the system drag threshold. The application
    // receives the pressed row and the press position in list DIPs after capture is released.
    Connection on_drag_started(std::function<void(std::size_t, layout::Point)> f) { return dragStarted_.connect(std::move(f)); }
    // In a tree, asks to show (true) or fold (false) a row's children: Right on a folded row,
    // Left on an open one, or UI Automation's ExpandCollapse. The list changes nothing itself;
    // the owner updates its rows and sets them again.
    Connection on_expand(std::function<void(std::size_t, bool)> f) { return expand_.connect(std::move(f)); }
private:
    friend class Picker;
    friend class PopupHost;
    friend class ContextMenu;
    class Row;
    class VirtualItem;
    void assign(Items, std::vector<std::size_t> selected, Index current, Index anchor, bool keepView);
    Row& realize(std::size_t);
    struct RowAnimation;
    std::shared_ptr<RowAnimation> animation_;
    [[nodiscard]] double natural_top(std::size_t) const noexcept;
    void position_row(Row&);
    void show_range(double);
    // Where row i starts in the content, and how tall it is, in DIPs; top(count) is the extent.
    [[nodiscard]] double top(std::size_t) const noexcept;
    [[nodiscard]] float row_height(std::size_t) const noexcept;
    // How many rows start before the content offset y.
    [[nodiscard]] std::size_t rows_before(double y) const noexcept;
    // The row at the content offset y, or nullopt past either end.
    [[nodiscard]] Index row_at(double y) const noexcept;
    [[nodiscard]] bool selectable(std::size_t) const;
    // False for a row whose command is disabled, which the keyboard passes by.
    [[nodiscard]] bool available(std::size_t) const;
    [[nodiscard]] bool separator(std::size_t i) const noexcept { return std::ranges::binary_search(separators_, i); }
    // A row's place among its peers, from 1, and their number, for UI Automation: among the rows
    // of a flat list, or the rows with the same parent in a tree, separators left out. 0 and 0
    // for a separator.
    [[nodiscard]] std::pair<int, int> place_in_set(std::size_t) const;
    [[nodiscard]] bool tree() const noexcept { return items_.level || items_.expanded; }
    [[nodiscard]] std::size_t level(std::size_t i) const { return items_.level ? items_.level(i) : 0; }
    [[nodiscard]] std::optional<bool> expansion(std::size_t i) const {
        return items_.expanded ? items_.expanded(i) : std::nullopt;
    }
    // Right and Left in a tree: open or fold the current row, or move to its child or parent.
    bool tree_key(bool right);
    // Selects a row, or makes a row that cannot be selected current, without scrolling.
    bool move_to(std::size_t, bool extend = false, bool toggle = false);
    bool selected_row(std::size_t i) const { return std::ranges::binary_search(selection_, i); }
    auto selection_guard() const;
    bool change_row(std::size_t, SelectionAction);
    void select_range(std::size_t first, std::size_t last, bool additive);
    void commit_selection(std::vector<std::size_t>, SelectionAction = SelectionAction::select);
    Element* find_row(std::size_t) const;
    [[nodiscard]] float row_width() const noexcept;
    std::vector<wil::com_ptr<IRawElementProviderSimple>> selection_providers();
    HRESULT item_runtime_id(std::size_t, SAFEARRAY**) const;
    void set_current(Index);
    void invalidate_row(std::size_t);
    void on_focus_changed(bool gained) override;
    void on_layout_updated() override;
    void on_detaching() noexcept override;
    // Selects the row under a right click first; the keyboard's position is the selected row's.
    bool on_context_menu(const ContextMenuEvent&) override;
    bool on_key(const KeyEvent& e) override { return navigate(e); }
    bool on_text_input(std::wstring_view text) override { return type_ahead(text); }
    std::shared_ptr<Element> content_, rows_;   // The rows, under the overlay.
    std::shared_ptr<HostedVisual> overlay_;
    Items items_;
    class Heights;
    std::unique_ptr<Heights> heights_;   // Only for variable heights or separators.
    std::uint64_t generation_{};   // Counts the times the items were set.
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);   // False once the list is gone.
    std::vector<std::size_t> separators_;   // The separator rows, in order.
    // In a tree, each group of rows with the same parent found so far, and the group of each of
    // its rows; found when a row is first realized, forgotten when the items change.
    mutable std::vector<std::vector<std::size_t>> peerGroups_;
    mutable std::unordered_map<std::size_t, std::size_t> peerGroup_;
    std::vector<std::size_t> selection_;
    std::uint64_t selectionRevision_{};
    Index current_, anchor_;
    RowRange visible_{};
    Signal<RowRange> visibleChanged_;
    float rowHeight_;
    bool menu_;
    bool multiple_;
    bool reserveGutter_{};
    bool popupFocus_{};
    const Window* cueWindow_{};   // Whose focus cue the rows show, while in a picker's popup window.
    std::wstring prefix_;
    std::uint64_t lastText_{};
    RowRenderer renderer_;
    SeparatorRenderer separatorRenderer_;
    Signal<Index> changed_;
    Signal<std::size_t> activated_;
    Signal<std::size_t, layout::Point> dragStarted_;
    Signal<std::size_t, bool> expand_;
};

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
// host's layer, inside the window; without one it shows in a PopupWindow of its own, below the
// trigger and as wide as it, which can reach past the window's edges. Either way the trigger keeps
// the keyboard and drives the list.
class Picker : public Pressable {
public:
    ~Picker() override;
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
    void set_row_renderer(List::RowRenderer renderer) { list_->set_row_renderer(std::move(renderer)); }
    void set_popup_renderer(Renderer renderer) { list_->set_renderer(std::move(renderer)); }
    void set_popup_tokens(std::optional<StyleTokens> tokens) { list_->set_tokens(tokens); }
    // A dropdown's value changed, or a menu's row was chosen, the same row again included.
    Connection on_selection(std::function<void(List::Index)> f) { return changed_.connect(std::move(f)); }
protected:
    Picker(std::wstring name, Items, bool menu, float rowHeight, float maxPopupHeight);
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
    void window_closed() noexcept;
    // Lets the popup window go after the current message, as one of its handlers may be running.
    void release_window() noexcept;
    [[nodiscard]] RECT screen_anchor(const ElementWindow& owner) const;
    std::shared_ptr<List> list_;
    std::unique_ptr<PopupWindow> window_;
    std::shared_ptr<StyleScope> scope_;   // The list's tokens inside the popup window.
    Connection windowClosed_;
    RECT anchor_{};
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    bool ignoreActivation_{};
    List::Index selected_;
    std::wstring selectedText_;
    float maxHeight_;
    bool menu_, preview_{};
    Signal<List::Index> changed_;
    Connection selection_, activation_;
};
// A menu of commands at a point, in a popup window that takes the keyboard: for a context menu
// request. A request from the keyboard makes the first enabled command current; one from the
// pointer leaves no row current, as Windows' menus do. Choosing a row closes the menu, raises
// on_activate, then runs the row's command. Keep it and show it again; it must not be destroyed
// from its own handlers except through Application::retire, which ~ContextMenu uses.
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
    void close();
    [[nodiscard]] bool is_open() const noexcept { return window_ && window_->is_open(); }
    void set_items(Items items) { list_->set_items(std::move(items)); }
    [[nodiscard]] const List& list() const noexcept { return *list_; }
    void set_row_renderer(List::RowRenderer renderer) { list_->set_row_renderer(std::move(renderer)); }
    void set_tokens(std::optional<StyleTokens>);
    void set_width(float width) { width_ = width; }
    [[nodiscard]] PopupWindow* popup_window() const noexcept { return window_.get(); }
    // After the menu closed, before the chosen row's command runs.
    Connection on_activate(std::function<void(std::size_t)> f) { return activated_.connect(std::move(f)); }
    Connection on_closed(std::function<void(PopupWindow::CloseReason)> f) { return closed_.connect(std::move(f)); }
private:
    bool show_at(ElementWindow& owner, layout::Point viewport, bool keyboard);
    void release() noexcept;
    std::shared_ptr<List> list_;
    std::shared_ptr<StyleScope> scope_;
    std::unique_ptr<PopupWindow> window_;
    std::optional<StyleTokens> tokens_;
    float maxHeight_, width_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    Signal<std::size_t> activated_;
    Signal<PopupWindow::CloseReason> closed_;
    Connection activation_, windowClosed_;
};

class Dropdown final : public Picker {
public:
    Dropdown(std::wstring name, Items items, float rowHeight = 32, float maxPopupHeight = 192)
        : Picker(std::move(name), std::move(items), false, rowHeight, maxPopupHeight) {}
};
class Menu final : public Picker {
public:
    Menu(std::wstring name, Items items, float rowHeight = 32, float maxPopupHeight = 192)
        : Picker(std::move(name), std::move(items), true, rowHeight, maxPopupHeight) {}
};

} // namespace composia::controls
