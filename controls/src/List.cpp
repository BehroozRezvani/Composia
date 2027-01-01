#include <composia/List.hpp>
#include "ListAutomation.hpp"
#include "ListHeights.hpp"
#include "ListPeers.hpp"
#include <composia/Application.hpp>
#include <winrt/Windows.UI.Composition.Interactions.h>
#include <composia/ElementWindow.hpp>
#include <composia/HostedVisual.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace composia::controls {
namespace {
namespace interactions = winrt::Windows::UI::Composition::Interactions;

// Between changes of origin the rows move together. Keep the whole first row on the canvas.
double canvas_origin(double first) noexcept {
    constexpr double block = 4096;
    return std::floor(first / block) * block;
}

bool selection_required(const List& list) {
    const auto* state = list.accessibility();
    return state && state->selection && state->selection->required;
}

// An STA owner receives the compositor's position samples on the window thread. Queue the
// layout work through Application so exceptions follow the normal window callback path.
struct RowMotionOwner : winrt::implements<RowMotionOwner, interactions::IInteractionTrackerOwner, winrt::non_agile> {
    explicit RowMotionOwner(std::function<void(float, bool)> changed) : changed(std::move(changed)) {}
    void ValuesChanged(const interactions::InteractionTracker&, const interactions::InteractionTrackerValuesChangedArgs& args) {
        if (args.RequestId()) { changed(args.Position().y, false); }
    }
    void IdleStateEntered(const interactions::InteractionTracker&, const interactions::InteractionTrackerIdleStateEnteredArgs& args) {
        if (args.RequestId()) { changed(1, true); }
    }
    void RequestIgnored(const interactions::InteractionTracker&, const interactions::InteractionTrackerRequestIgnoredArgs&) { changed(1, true); }
    void InteractingStateEntered(const interactions::InteractionTracker&, const interactions::InteractionTrackerInteractingStateEnteredArgs&) {}
    void InertiaStateEntered(const interactions::InteractionTracker&, const interactions::InteractionTrackerInertiaStateEnteredArgs&) {}
    void CustomAnimationStateEntered(const interactions::InteractionTracker&, const interactions::InteractionTrackerCustomAnimationStateEnteredArgs&) {}
    std::function<void(float, bool)> changed;
};
}

struct List::RowAnimation {
    RowRange range;
    interactions::InteractionTracker tracker{nullptr};
    std::function<void(bool)> changed;
    double top{}, height{}, revealed{};
    float progress{};
    bool closing{}, queued{}, reachedEnd{}, finished{};
    bool hiding(std::size_t index) const noexcept { return closing && index >= range.first && index < range.end; }
};

Items Items::strings(std::vector<std::wstring> labels) {
    auto data = std::make_shared<const std::vector<std::wstring>>(std::move(labels));
    return {data->size(), [data](std::size_t i) { return data->at(i); }};
}

class List::Row final : public Pressable {
public:
    Row(List& list, std::size_t i)
        : Pressable(list.separator(i) ? std::wstring{} : list.items_.label(i),
                    list.separator(i) ? UIA_SeparatorControlTypeId
                    : list.menu_      ? UIA_MenuItemControlTypeId
                    : list.tree()     ? UIA_TreeItemControlTypeId : UIA_ListItemControlTypeId),
          owner(&list), index(i), separator(list.separator(i)) {
        set_focusable(false);
        auto a = *accessibility();
        a.runtimeId = [this](SAFEARRAY** out) {
            return owner ? Automation::item_runtime_id(*owner, index, out) : UIA_E_ELEMENTNOTAVAILABLE;
        };
        // A separator is only a line: nothing to choose, select, open or run.
        if (separator) {
            set_accessibility(std::move(a));
            return;
        }
        if (list.selectable(i)) {
            a.selected = list.selected_row(i);
            a.select = [this](SelectionAction action) { return owner && owner->change_row(index, action); };
        }
        a.invoke = [this] { choose(true); };
        describe(a, list.menu_ ? std::nullopt : list.expansion(i),
            list.items_.checked ? list.items_.checked(i) : std::nullopt);
        if (list.items_.accelerator) { a.acceleratorKey = list.items_.accelerator(i); }
        depth = list.level(i);
        if (!list.items_.level) { std::tie(a.positionInSet, a.sizeOfSet) = list.place_in_set(i, depth); }
        if (list.tree()) {
            a.level = static_cast<int>(std::min<std::size_t>(depth, INT_MAX - 1)) + 1;
        }
        set_accessibility(std::move(a));
        if (list.items_.command) {
            command = list.items_.command(i);
            if (command) {
                set_available(command->enabled.get());
                availability = command->enabled.on_change([this](bool) { set_available(command->enabled.get()); });
            }
        }
        if (list.items_.content) {
            if (auto content = list.items_.content(i)) { add(std::move(content)); }
        }
    }
    std::pair<int, int> automation_position() const override {
        if (!owner || separator) { return {}; }
        return owner->place_in_set(index, depth);
    }
    std::optional<double> scroll_item_start() const noexcept override {
        if (owner) { return owner->top(index); }
        return {};
    }
    void watch_focus_exit(bool value) noexcept { relayout_on_focus_exit(value); }
    bool automation_focusable() const noexcept override {
        return owner && !separator && owner->focusable() && !(owner->animation_ && owner->animation_->hiding(index));
    }
    bool request_automation_focus() override {
        if (!automation_focusable()) { return false; }
        owner->reveal(index);
        update_host_layout();
        if (!automation_focusable() || !interactive() || !host_window()) { return false; }
        owner->set_current(index);
        if (!owner || !owner->request_focus()) { return false; }
        return owner && owner->current_ == index;
    }
    void describe(ElementAccessibility& a, std::optional<bool> open, std::optional<bool> on) {
        if (open) {
            if (a.expansion) { a.expansion->on = *open; }
            else { a.expansion = ElementAccessibility::Switch{*open, [this](bool on) {
                if (owner) { owner->expand_.emit(index, on); }
            }}; }
        } else { a.expansion.reset(); }
        if (!on) { a.toggle.reset(); }
        else if (a.toggle) { a.toggle->on = *on; }
        else { a.toggle = ElementAccessibility::Switch{*on, [this](bool) { choose(true); }}; }
    }
    void activate() override {
        if (separator) { return; }
        // One click chooses in a menu, or in a picker's popup; elsewhere it takes two.
        choose(doubleClick || (owner && (owner->menu_ || owner->popupFocus_)), modifiers);
    }
    bool on_pointer(const PointerEvent& e) override {
        // Presses on a separator do nothing; the wheel goes on to the list.
        if (separator) { return false; }
        if (owner && owner->menu_ && !owner->dragStarted_.connected()) {
            if (e.kind == PointerEvent::Kind::down && e.button == PointerEvent::Button::left) {
                return owner->begin_menu_press(index);
            }
            if (e.kind == PointerEvent::Kind::move && !owner->menuPress_) {
                if (hovered() && owner->pointer_moved()) { owner->hover_menu_row(index); }
                return false;
            }
        }
        if (e.kind == PointerEvent::Kind::down && owner) { owner->clear_prefix(); }
        if (e.kind == PointerEvent::Kind::down && e.button == PointerEvent::Button::left) {
            doubleClick = e.doubleClick;
            modifiers = e.modifiers;
            const bool handled = Pressable::on_pointer(e);
            if (state().pressed && owner && owner->dragStarted_.connected() && owner->selectable(index) && owner) {
                const auto* window = host_window();
                const auto dpi = window ? window->dpi() : USER_DEFAULT_SCREEN_DPI;
                const float scale = static_cast<float>(dpi) / USER_DEFAULT_SCREEN_DPI;
                press = DragPress{list_position(e.position), {
                    std::abs(GetSystemMetricsForDpi(SM_CXDRAG, dpi)) / scale,
                    std::abs(GetSystemMetricsForDpi(SM_CYDRAG, dpi)) / scale}};
            }
            return handled;
        }
        if (e.kind == PointerEvent::Kind::move && press && owner && owner->dragStarted_.connected()) {
            const auto point = list_position(e.position);
            const auto start = press->start;
            if (std::abs(point.x - start.x) > press->distance.width || std::abs(point.y - start.y) > press->distance.height) {
                // A drag handler may enter a modal loop or replace the model. Finish the
                // press before selecting or handing it off so its release cannot click.
                release_pointer();
                if (owner && interactive() && !owner->selected_row(index)) {
                    owner->move_to(index, modifiers & MK_SHIFT, modifiers & MK_CONTROL);
                }
                if (owner && interactive() && owner->selected_row(index)) {
                    owner->set_current(index);
                    owner->dragStarted_.emit(index, start);
                }
                return true;
            }
        }
        return Pressable::on_pointer(e);
    }
    void on_capture_lost() noexcept override {
        press.reset();
        Pressable::on_capture_lost();
    }
    layout::Point list_position(layout::Point local) const noexcept {
        const auto row = viewport_bounds(), list = owner->viewport_bounds();
        return {local.x + row.x - list.x, local.y + row.y - list.y};
    }
    void choose(bool invoke, unsigned keys = 0) {
        if (!owner) { return; }
        auto* const list = owner;
        if (!invoke) { list->move_to(index, keys & MK_SHIFT, keys & MK_CONTROL); return; }
        {
            // A click or automation invoke selects first. Its activation commits the choice.
            const auto alive = list->alive_;
            const auto previous = std::exchange(list->choosing_, index);
            const auto restore = wil::scope_exit([&] { if (*alive) { list->choosing_ = previous; } });
            if (!list->move_to(index, keys & MK_SHIFT, keys & MK_CONTROL)) { return; }
        }
        if (owner && owner->current() == index) { owner->activate_selected(); }
    }
    void paint(ScopedSurfaceDraw& draw) override {
        if (!owner) { return; }
        if (separator) {
            const auto b = bounds();
            const auto tokens = owner->tokens();
            if (owner->separatorRenderer_) {
                owner->separatorRenderer_(draw, index, {b.width, b.height}, tokens);
            } else {
                const float y = std::floor(b.height / 2);
                draw.context()->FillRectangle({tokens.padding, y, std::max(tokens.padding, b.width - tokens.padding), y + 1},
                    draw.solid_brush(tokens.border));
            }
            return;
        }
        render(draw, owner->renderer_);
    }
    void paint_over(ScopedSurfaceDraw& draw) override {
        if (owner && !separator) { render(draw, owner->rowOverlay_); }
    }
    void render(ScopedSurfaceDraw& draw, const RowRenderer& renderer) {
        if (!renderer) { return; }
        auto s = state();
        if (owner->menuPress_) { s.pressed = *owner->menuPress_ == index; }
        // A checked row is not a selected one: selection is the highlight.
        s.selected = owner->selected_row(index);
        s.focused = owner->current_ == index && (owner->focused() || owner->popupFocus_);
        // In a picker's popup window, the trigger's window has the keyboard and its cue.
        const Window* window = owner->cueWindow_;
        if (!window) { window = owner->host_window(); }
        s.focusVisible = s.focused && window && window->focus_visible();
        auto b = bounds();
        renderer(draw, index, name(), {b.width, b.height}, s, owner->tokens());
    }
    List* owner;
    const std::size_t index;
    std::size_t depth{};
    std::shared_ptr<Command> command;
    Connection availability;
    const bool separator;
    bool doubleClick{};
    unsigned modifiers{};
    struct DragPress { layout::Point start; layout::Size distance; };
    std::optional<DragPress> press;
};

List::List(std::wstring name, Items items, float rowHeight, float height, ListRole role, ListSelection selection)
    : ScrollView(std::move(name), layout::Axis::vertical, height),
      content_(std::make_shared<Element>(ElementLayout{ElementLayout::Kind::overlay})),
      rows_(std::make_shared<Element>(ElementLayout{ElementLayout::Kind::canvas})), rowHeight_(rowHeight),
      menu_(role == ListRole::menu), multiple_(selection == ListSelection::multiple) {
    if (menu_ && multiple_) { throw std::invalid_argument("A menu chooses a single item"); }
    if (!std::isfinite(rowHeight) || rowHeight <= 0) { throw std::invalid_argument("Expected a positive row height"); }
    auto a = *accessibility();
    a.controlType = menu_ ? UIA_MenuControlTypeId : UIA_ListControlTypeId;
    a.selection = ElementAccessibility::Selection{multiple_, false};
    a.selection->providers = [this] { return Automation::selection_providers(*this); };
    a.selection->current = [this] { return current_ ? Automation::item_provider(*this, *current_, automation_peer(*this)) : nullptr; };
    a.selection->count = [this] { return static_cast<int>(std::min<std::size_t>(selection_.size(), INT_MAX)); };
    a.selection->item = [this](ElementAccessibility::Selection::Item which) { return Automation::selection_item(*this, which); };
    a.findItem = [this](IRawElementProviderSimple* startAfter, PROPERTYID propertyId, const VARIANT& value,
                        IRawElementProviderSimple** found) {
        return Automation::find_item(*this, startAfter, propertyId, value, found);
    };
    set_accessibility(std::move(a));
    content_->add(rows_);
    set_content(content_);
    observe_layout();
    set_items(std::move(items));
}
List::~List() {
    *alive_ = false;
    animation_.reset();
    for (auto& child : rows_->children()) { static_cast<Row&>(*child).owner = nullptr; }
}
void List::set_items(Items items) {
    const auto alive = alive_;
    if (assign(std::move(items), {}, {}, {}, false) && *alive) { changed_.emit({}); }
}
void List::replace_items(Items items, Index selected, Index current) {
    std::vector<std::size_t> rows;
    if (selected) { rows.push_back(*selected); }
    assign(std::move(items), std::move(rows), current ? current : selected, selected, true);
}
void List::replace_items(Items items, std::vector<std::size_t> selected, Index current, Index anchor) {
    assign(std::move(items), std::move(selected), current, anchor, true);
}
namespace {
std::uint64_t next_generation() noexcept {
    static std::atomic<std::uint64_t> counter{};
    return ++counter;
}
}
void List::retire_generation() noexcept { generation_ = next_generation(); }

bool List::assign(Items items, std::vector<std::size_t> selected, Index current, Index anchor, bool keepView) {
    if (discardingRow_) { throw std::logic_error("Cannot replace list items while removing a row"); }
    if (items.count && !items.label) { throw std::invalid_argument("A list needs row labels"); }
    if (!std::ranges::is_sorted(selected)) { std::ranges::sort(selected); }
    selected.erase(std::unique(selected.begin(), selected.end()), selected.end());
    if ((!selected.empty() && selected.back() >= items.count) || (current && *current >= items.count) || (anchor && *anchor >= items.count)) {
        throw std::out_of_range("Invalid list index");
    }
    if (!multiple_ && selected.size() > 1) { throw std::invalid_argument("A single-selection list takes one selected row"); }
    std::vector<std::size_t> separators;
    if (items.separator) {
        for (std::size_t i = 0; i < items.count; ++i) {
            if (items.separator(i)) { separators.push_back(i); }
        }
    }
    const auto isSeparator = [&](std::size_t i) { return std::ranges::binary_search(separators, i); };
    for (auto row : selected) {
        if (isSeparator(row) || (items.selectable && !items.selectable(row))) { throw std::invalid_argument("The row cannot be selected"); }
    }
    if ((current && isSeparator(*current)) || (anchor && isSeparator(*anchor))) { throw std::invalid_argument("A separator cannot take the keyboard"); }
    std::unique_ptr<Heights> heights;
    double extent{};
    const auto build_default_heights = [&] {
        heights.reset();
        extent = double(items.count) * rowHeight_;
        if (items.count && !separators.empty()) {
            std::vector<float> rows(items.count, rowHeight_);
            for (auto i : separators) { rows[i] = separatorHeight; }
            heights = std::make_unique<Heights>(std::move(rows));
            extent = heights->top(items.count);
        } else { Heights::validate_extent(extent, rowHeight_); }
    };
    const float usedRowHeight = rowHeight_;
    if (items.count && items.height) {
        std::vector<float> rows;
        rows.reserve(items.count);
        for (std::size_t i = 0; i < items.count; ++i) { rows.push_back(Heights::checked(items.height(i))); }
        heights = std::make_unique<Heights>(std::move(rows));
        extent = heights->top(items.count);
    } else { build_default_heights(); }
    const auto alive = alive_;
    const auto generation = generation_;
    animation_.reset();
    if (menuPress_) {
        menuPress_.reset();
        release_pointer();
        if (!*alive || generation_ != generation) { return false; }
    }
    while (!rows_->children().empty()) {
        if (!discard_row(rows_->children().back())) { return false; }
    }
    if (rowHeight_ != usedRowHeight && !items.height) { build_default_heights(); }
    const bool hadSelection = !selection_.empty();
    selection_.clear();
    anchor_ = anchor;
    current_.reset();
    clear_prefix();
    items_ = std::move(items);
    generation_ = next_generation();
    heights_ = std::move(heights);
    separators_ = std::move(separators);
    peers_.reset();
    if (!menu_) {
        const long role = tree() ? UIA_TreeControlTypeId : UIA_ListControlTypeId;
        if (accessibility()->controlType != role) {
            auto a = *accessibility();
            a.controlType = role;
            set_accessibility(std::move(a));
        }
    }
    rows_->set_preferred_size({0, static_cast<float>(extent)});
    if (!keepView) { set_scroll_offset(0); }
    invalidate_measure();
    selection_ = std::move(selected);
    current_ = current;
    if (!selection_.empty() && !multiple_) { realize(selection_.front()); }
    if (current_) { realize(*current_); }
    notify_current_changed();
    return hadSelection;
}
void List::set_row_renderer(RowRenderer renderer, RowRenderer overlay) {
    renderer_ = std::move(renderer);
    rowOverlay_ = std::move(overlay);
    invalidate();
}
void List::set_default_row_height(float height) {
    if (Heights::checked(height) == rowHeight_) { return; }
    if (items_.height) { rowHeight_ = height; return; }
    std::unique_ptr<Heights> heights;
    if (separators_.empty()) {
        Heights::validate_extent(double(items_.count) * height, height);
    } else {
        std::vector<float> rows(items_.count, height);
        for (auto i : separators_) { rows[i] = separatorHeight; }
        heights = std::make_unique<Heights>(std::move(rows));
    }
    resize_rows([&] {
        heights_ = std::move(heights);
        rowHeight_ = height;
    });
}
// Keeps the first visible row where it is.
void List::resize_rows(const std::function<void()>& change) {
    const auto first = row_at(scroll_offset());
    const double inset = first ? scroll_offset() - top(*first) : 0;
    change();
    animation_.reset();
    if (first) {
        const auto start = top(*first);
        const auto bottom = top(*first + 1);
        // If the row shrank past the inset, leave part of it visible even after the canvas
        // translation rounds to a float.
        const auto origin = canvas_origin(start);
        const auto last = std::nextafter(static_cast<float>(bottom - origin), 0.f);
        set_scroll_offset(std::clamp(start + inset, start, std::max(start, origin + last)));
    }
    rows_->set_preferred_size({0, static_cast<float>(top(items_.count))});
    invalidate_measure();   // A batch can move rows without changing the total extent.
}
void List::set_reserve_scrollbar_gutter(bool reserve) {
    if (reserve == reserveGutter_) { return; }
    reserveGutter_ = reserve;
    invalidate_measure();
}
void List::set_separator_renderer(SeparatorRenderer renderer) { separatorRenderer_ = std::move(renderer); invalidate(); }
std::size_t List::realized_count() const noexcept { return rows_->children().size(); }

double List::natural_top(std::size_t index) const noexcept {
    return heights_ ? heights_->top(index) : double(index) * rowHeight_;
}
double List::top(std::size_t index) const noexcept {
    const auto full = natural_top(index);
    if (!animation_) { return full; }
    return full - std::clamp(full - (animation_->top + animation_->revealed), 0.0, animation_->height - animation_->revealed);
}
float List::row_height(std::size_t index) const noexcept {
    return heights_ ? heights_->height(index) : rowHeight_;
}
std::size_t List::rows_before(double y) const noexcept {
    if (y <= 0) { return 0; }
    if (animation_ && y > animation_->top + animation_->revealed) { y += animation_->height - animation_->revealed; }
    if (heights_) { return heights_->index(y, true); }
    return static_cast<std::size_t>(std::min(double(items_.count), std::ceil(y / rowHeight_)));
}
List::Index List::row_at(double y) const noexcept {
    if (y < 0 || y >= top(items_.count)) { return std::nullopt; }
    if (animation_ && y >= animation_->top + animation_->revealed) { y += animation_->height - animation_->revealed; }
    if (heights_) { return std::min(items_.count - 1, heights_->index(y)); }
    return std::min(items_.count - 1, static_cast<std::size_t>(y / rowHeight_));
}

std::pair<int, int> List::place_in_set(std::size_t index, std::size_t depth) {
    if (separator(index)) { return {0, 0}; }
    const auto number = [](std::size_t n) { return static_cast<int>(std::min<std::size_t>(n, INT_MAX)); };
    if (!items_.level) {
        const auto before = static_cast<std::size_t>(std::ranges::lower_bound(separators_, index) - separators_.begin());
        return {number(index + 1 - before), number(items_.count - separators_.size())};
    }
    if (!peers_) { peers_ = std::make_unique<Peers>(); }
    const auto* run = peers_->find(index);
    while (!run) {
        if (!peers_->discover(*this, index, depth)) { return {}; }
        run = peers_->find(index);
    }
    return {number(run->before + (index - run->first) + 1), run->size};
}

bool List::available(std::size_t index) const {
    if (animation_ && animation_->hiding(index)) { return false; }
    const auto read = items_.command;
    const auto command = read ? read(index) : nullptr;
    return !command || command->enabled.get();
}

bool List::selectable(std::size_t index) const {
    const auto read = items_.selectable;
    return !separator(index) && (!read || read(index));
}
void List::invalidate_row(std::size_t index) {
    for (const auto& child : rows_->children()) {
        if (static_cast<Row&>(*child).index == index) { child->invalidate(); return; }
    }
}
void List::set_current(Index index) {
    if (index == current_) { return; }
    if (current_) { invalidate_row(*current_); }
    current_ = index;
    if (current_) { invalidate_row(*current_); }
    notify_current_changed();
}
void List::commit_selection(std::vector<std::size_t> next, SelectionAction action) {
    if (next == selection_) { return; }
    std::vector<SelectionUpdate> updates;
    for (const auto& child : rows_->children()) {
        auto& row = static_cast<Row&>(*child);
        const bool on = std::ranges::binary_search(next, row.index);
        if (on != selected_row(row.index)) { updates.push_back({child, on}); }
    }
    if (!multiple_ && updates.size() == 2 && updates.front().selected) { std::swap(updates.front(), updates.back()); }
    selection_ = std::move(next);
    ++selectionRevision_;
    const auto current = selection_guard();
    // Automation callbacks can replace the items or make a newer selection.
    apply_selection(updates, multiple_ ? std::nullopt : std::optional{action});
    if (!current()) { return; }
    if (multiple_) { notify_selection_changed(); }
    else {
        // A detached popup has no layout pass to release its previous choice.
        if (!layout_updates() && !discardingRow_ && !updates.empty() && !updates.front().selected) {
            const auto& previous = updates.front().item;
            if (previous->parent() == rows_.get() && !discard_row(previous)) { return; }
        }
        invalidate_measure();
    }
    if (current()) { changed_.emit(selected()); }
}
bool List::change_row(std::size_t index, SelectionAction action, bool byCode) {
    // Any callback of the model can hide the list or destroy its owning menu/picker.
    const auto current = [this, byCode, same = selection_guard()] {
        return same() && !ownerGone_ && (byCode ? enabled_when_shown() : enabled());
    };
    if (!selectable(index) || !current() || !available(index) || !current()) { return false; }
    if (action == SelectionAction::remove && selection_.size() == 1 && selected() == index && selection_required(*this)) {
        return false;
    }
    if (!multiple_) {
        if (action == SelectionAction::add && selected() && selected() != index) { return false; }
        if (action == SelectionAction::remove) {
            if (selected() == index) { select(std::nullopt); }
            return true;
        }
        // A collapsed page cannot run layout to retire each previous selection.
        if (!byCode || enabled()) {
            realize(index);
            if (!current()) { return false; }
        }
    }
    set_current(index);
    anchor_ = index;
    if (action == SelectionAction::select || !multiple_) { commit_selection({index}, action); return true; }
    const bool adding = action == SelectionAction::add;
    if (selected_row(index) == adding) { return true; }
    auto next = selection_;
    const auto at = std::ranges::lower_bound(next, index);
    if (adding) { next.insert(at, index); } else { next.erase(at); }
    commit_selection(std::move(next));
    return true;
}
bool List::select_range(std::size_t first, std::size_t last, bool additive, Index to) {
    const auto current = [this, same = selection_guard()] { return same() && !ownerGone_; };
    // Keep the readers alive once for the whole range, including Ctrl+A.
    const auto canSelect = items_.selectable;
    const auto commandAt = items_.command;
    std::vector<std::size_t> next;
    const auto begin = std::ranges::lower_bound(selection_, first);
    const auto end = std::ranges::upper_bound(selection_, last);
    if (additive) { next.insert(next.end(), selection_.begin(), begin); }
    for (auto i = first; i <= last; ++i) {
        const bool eligible = !separator(i) && (!canSelect || canSelect(i));
        if (!current()) { return false; }
        const bool allowed = eligible && (!animation_ || !animation_->hiding(i));
        const auto command = allowed && commandAt ? commandAt(i) : nullptr;
        if (!current()) { return false; }
        if ((allowed && (!command || command->enabled.get())) || (additive && selected_row(i))) { next.push_back(i); }
    }
    if (additive) { next.insert(next.end(), end, selection_.end()); }
    if (!enabled()) { return false; }
    if (to) { set_current(to); }
    if (current() && !(next.empty() && selection_required(*this))) { commit_selection(std::move(next)); }
    return true;
}
Element* List::find_row(std::size_t index) const {
    auto rows = rows_->children();
    const auto at = std::ranges::lower_bound(rows, index, {}, [](const auto& e) { return static_cast<Row&>(*e).index; });
    return at != rows.end() && static_cast<Row&>(**at).index == index ? at->get() : nullptr;
}
bool List::move_to(std::size_t index, bool extend, bool toggle) {
    const auto current = selection_guard();
    if (ownerGone_ || separator(index) || !available(index) || !current() || ownerGone_ || !enabled()) { return false; }
    if (multiple_ && extend) {
        if (!anchor_) { anchor_ = current_.value_or(index); }
        return select_range(std::min(*anchor_, index), std::max(*anchor_, index), toggle, index);
    }
    const bool canSelect = selectable(index);
    if (!current() || ownerGone_ || !enabled()) { return false; }
    if (canSelect) {
        if (!multiple_ || !toggle) { return change_row(index, SelectionAction::select); }
        return change_row(index, selected_row(index) ? SelectionAction::remove : SelectionAction::add);
    }
    realize(index);
    if (!current() || ownerGone_ || !enabled()) { return false; }
    if (multiple_) { anchor_ = index; }
    set_current(index);
    return true;
}

List::Row& List::realize(std::size_t index) {
    auto rows = rows_->children();
    auto it = std::lower_bound(rows.begin(), rows.end(), index, [](const auto& child, auto i) {
        return static_cast<Row&>(*child).index < i;
    });
    if (it != rows.end() && static_cast<Row&>(**it).index == index) { return static_cast<Row&>(**it); }
    const auto at = static_cast<std::size_t>(it - rows.begin());
    auto row = std::make_shared<Row>(*this, index);
    position_row(*row);
    rows_->insert(at, row);
    return *row;
}
bool List::discard_row(std::shared_ptr<Element> child) {
    // A leave callback can reenter before remove has unlinked the row. Another
    // replacement would then try to remove that same child forever.
    const auto alive = alive_;
    auto& row = static_cast<Row&>(*child);
    discardingRow_ = true;
    row.owner = nullptr;
    const auto reset = wil::scope_exit([&] {
        if (*alive) {
            discardingRow_ = false;
            if (child && row.parent()) { row.owner = this; } // A callback threw before removal.
        }
    });
    rows_->remove(row);
    child.reset(); // Destroying row content can release the list too.
    return *alive;
}
void List::position_row(Row& row) {
    const auto y = top(row.index);
    const auto visible = static_cast<float>(top(row.index + 1) - y);
    const auto width = row_width();
    const auto height = row_height(row.index);
    row.set_offset({0, static_cast<float>(y - origin_)});
    row.set_preferred_size({width, height});
    row.set_clip(visible < height ? std::optional{layout::Rect{0, 0, width, visible}} : std::nullopt);
}

void List::show_range(double extent) {
    animation_->revealed = std::clamp(extent, 0.0, animation_->height);
    rows_->set_preferred_size({0, static_cast<float>(top(items_.count))});
    invalidate_measure();
}

void List::end_row_animation() {
    if (!animation_) { return; }
    animation_.reset();
    rows_->set_preferred_size({0, static_cast<float>(natural_top(items_.count))});
    invalidate_measure();
}

void List::on_detaching() noexcept {
    menuPress_.reset();
    try { end_row_animation(); } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}

void List::animate_rows(RowRange range, bool open, std::chrono::milliseconds duration, std::function<void(bool)> changed) {
    if (range.first >= range.end || range.end > items_.count || duration.count() < 0) {
        throw std::invalid_argument("Expected a nonempty range of rows and a nonnegative duration");
    }
    const auto height = natural_top(range.end) - natural_top(range.first);
    const auto from = animation_ && animation_->range == range ? animation_->revealed : (open ? 0.0 : height);
    const auto to = open ? height : 0.0;
    auto state = std::make_shared<RowAnimation>();
    state->range = range;
    state->closing = !open;
    state->changed = std::move(changed);
    animation_ = state;
    state->top = natural_top(range.first);
    state->height = height;
    show_range(from);
    auto* host = host_window();
    if (host) { host->request_frame(); }
    if (!host || !duration.count() || from == to) {
        state->finished = true;
        show_range(to);
        if (state->changed) { state->changed(true); }
        return;
    }
    auto& app = host->application();
    const auto weak = std::weak_ptr{state};
    const auto owner = winrt::make<RowMotionOwner>([this, weak, alive = std::weak_ptr{alive_}, &app, from, to](float progress, bool finished) {
        const auto pending = weak.lock();
        if (!pending || alive.expired() || pending->finished) { return; }
        pending->progress = progress;
        pending->reachedEnd |= finished;
        if (std::exchange(pending->queued, true)) { return; }
        app.post([this, weak, alive, from, to] {
            const auto active = weak.lock();
            const auto live = alive.lock();
            if (!live || !*live || !active || active != animation_ || active->finished) { return; }
            active->queued = false;
            active->finished = active->reachedEnd;
            if (active->finished) { active->tracker = nullptr; }
            if (auto* window = host_window()) { window->request_frame(); }
            show_range(active->finished ? to : std::lerp(from, to, static_cast<double>(active->progress)));
            if (active->changed) { active->changed(active->finished); }
        });
    });
    try {
        const auto& compositor = app.compositor();
        state->tracker = interactions::InteractionTracker::CreateWithOwner(compositor, owner);
        state->tracker.MaxPosition({0, 1, 0});
        const auto motion = compositor.CreateVector3KeyFrameAnimation();
        motion.InsertKeyFrame(1, {0, 1, 0}, compositor.CreateCubicBezierEasingFunction({0.2f, 0}, {0, 1}));
        motion.Duration(std::chrono::milliseconds{std::max(1LL, std::llround(duration.count() * std::abs(to - from) / height))});
        state->tracker.TryUpdatePositionWithAnimation(motion);
    } catch (const winrt::hresult_error&) {
        // The data change still completes if Windows cannot start the optional motion.
        LOG_CAUGHT_EXCEPTION();
        state->finished = true;
        state->tracker = nullptr;
        show_range(to);
        if (state->changed) { state->changed(true); }
    }
}

void List::on_layout_updated() {
    if (discardingRow_) { return; }
    // Constrain child measurement too: a row's content can ask for more than its preferred width.
    const float gutter = reserveGutter_ ? scrollbar_gutter() : 0;
    rows_->set_layout({.kind = ElementLayout::Kind::canvas, .padding = {.right = gutter}});
    // The rows from the one at the top of the viewport to the last that starts inside it.
    const double offset = scroll_offset();
    RowRange range{};
    const auto view = content_viewport();
    if (view.width > 0 && view.height > 0) {
        if (const auto start = row_at(offset)) { range = {*start, rows_before(offset + view.height)}; }
    }
    const auto origin = canvas_origin(top(range.first));
    if (origin != origin_) {
        origin_ = origin;
        if (overlayFrame_) { overlayFrame_->set_offset({0, -static_cast<float>(origin_)}); }
        invalidate_measure();
    }
    for (auto n = realized_count(); n > 0; --n) {
        auto& row = static_cast<Row&>(*rows_->children()[n - 1]);
        const bool offscreen = row.index < range.first || row.index >= range.end;
        if ((multiple_ || selected() != row.index) && current_ != row.index &&
            ((!row.contains_focus() && offscreen) || top(row.index) == top(row.index + 1))) {
            if (!discard_row(rows_->children()[n - 1])) { return; }
        } else {
            row.watch_focus_exit(offscreen && row.contains_focus());
            position_row(row);
        }
    }
    for (auto i = range.first; i < range.end;) {
        if (animation_ && i < animation_->range.end && top(i) == top(i + 1)) { i = animation_->range.end; }
        else { realize(i++); }
    }
    // A programmatic choice made while hidden may still need its offscreen row.
    if (const auto row = selected(); !multiple_ && row && (*row < range.first || *row >= range.end)) { realize(*row); }
    // Let new rows and a changed canvas origin settle before observers hit-test them.
    if (layout_pending()) { return; }
    if (std::exchange(visible_, range) != range) {
        visibleChanged_.emit(range);
        if (layout_pending()) { return; }
    }
    ScrollView::on_layout_updated();
}
bool List::on_context_menu(const ContextMenuEvent& e) {
    auto event = e;
    if (!e.keyboard) {
        clear_prefix();
        if (const auto row = index_at(e.position)) {
            if (multiple_ && selected_row(*row)) { set_current(*row); }
            else { move_to(*row); }
        }
    } else if (const auto* row = current_ ? find_row(*current_) : nullptr) {
        const auto visible = row->viewport_bounds(true);
        if (visible.width > 0 && visible.height > 0) {
            event.position.y = visible.y + visible.height - viewport_bounds().y;
        }
    }
    return Control::on_context_menu(event);
}
bool List::select(Index index) {
    if (index) { return select(*index, SelectionAction::select); }
    if (!selection_.empty() && selection_required(*this)) { return false; }
    if (!multiple_ && current_ == selected()) { set_current({}); }
    anchor_.reset();
    commit_selection({});
    return true;
}
bool List::go_to(std::size_t index) {
    if (index >= items_.count) { throw std::out_of_range("Invalid list index"); }
    const auto alive = alive_;
    const auto generation = generation_;
    const auto focusRev = focus_revision();
    if (!move_to(index)) { return false; }
    if (*alive && generation_ == generation && current_ == index &&
        !(focus_revision() != focusRev && contains_focus() && !focused())) {
        reveal(index);
    }
    return true;
}
bool List::select(std::size_t index, SelectionAction action) {
    if (index >= items_.count) { throw std::out_of_range("Invalid list index"); }
    return change_row(index, action, true);
}
List::Index List::index_at(layout::Point point) const noexcept {
    const auto view = content_viewport();
    if (!view.contains(point.x, point.y) || point.x - view.x >= row_width()) { return std::nullopt; }
    return row_at(double(point.y - view.y) + scroll_offset());
}
void List::refresh(std::size_t index) {
    if (index >= items_.count) { throw std::out_of_range("Invalid list index"); }
    const auto alive = alive_;
    const auto generation = generation_;
    const auto valid = [&](const Row& row) noexcept {
        return *alive && row.owner && !ownerGone_ && generation_ == generation;
    };
    for (const auto& child : rows_->children()) {
        auto& row = static_cast<Row&>(*child);
        if (row.index != index) { continue; }
        const auto keep = child;
        if (!row.separator) {
            if (ownerGone_) { return; }
            // A query can replace the model or release the list or its owning menu/picker.
            // Keep each callable alive and stop at the first invalidation.
            const auto label = items_.label;
            auto name = label(index);
            if (!valid(row)) { return; }
            const auto expanded = items_.expanded;
            const auto open = !menu_ && expanded ? expanded(index) : std::nullopt;
            if (!valid(row)) { return; }
            const auto key = items_.accelerator;
            auto accelerator = key ? key(index) : std::wstring{};
            if (!valid(row)) { return; }
            const auto checked = items_.checked;
            const auto on = checked ? checked(index) : std::nullopt;
            if (!valid(row)) { return; }
            const auto& old = *row.accessibility();
            const auto state = [](const auto& value) { return value ? std::optional{value->on} : std::nullopt; };
            if (name != old.name || accelerator != old.acceleratorKey || on != state(old.toggle) || open != state(old.expansion)) {
                auto a = old;
                a.name = std::move(name);
                a.acceleratorKey = std::move(accelerator);
                row.describe(a, open, on);
                row.set_accessibility(std::move(a));
            }
        }
        row.invalidate();
        return;
    }
}
bool List::refresh_heights(RowRange range) {
    if (range.first > range.end || range.end > items_.count) { throw std::out_of_range("Invalid list range"); }
    if (!items_.height || range.first == range.end) { return false; }
    // A model callback can replace the list or its items. Keep the reader alive through
    // each call and discard this batch if it no longer describes the same rows.
    const auto alive = alive_;
    const auto generation = generation_;
    const auto read = items_.height;
    std::vector<float> next;
    // Retry one interrupted batch, without looping on a model that changes on every read.
    const auto first = range.first;
    for (int attempt = 0; ; ++attempt) {
        const auto revision = heightRevision_;
        next.clear();
        for (auto i = first; i < range.end; ++i) {
            const float height = read(i);
            if (!*alive || generation != generation_) { return false; }
            if (revision != heightRevision_) { break; }
            Heights::checked(height);
            if (next.empty()) {
                if (height == row_height(i)) { continue; }
                range.first = i;
                next.reserve(range.end - i);
            }
            next.push_back(height);
        }
        if (revision == heightRevision_) { break; }
        if (attempt) { return false; }
    }
    if (next.empty()) { return false; }
    resize_rows([&] {
        heights_->replace(range, next);
        ++heightRevision_;
    });
    return true;
}
void List::set_overlay(std::shared_ptr<HostedVisual> overlay) {
    if (overlay == overlay_) { return; }
    std::shared_ptr<Element> frame;
    if (overlay) {
        validate_child(overlay.get());
        // The visual spans the document. Its frame moves independently of the rows and
        // leaves the pointer to them.
        frame = std::make_shared<Element>();
        frame->set_hit_testable(false);
        frame->set_offset({0, -static_cast<float>(origin_)});
        frame->add(overlay);
        content_->add(frame);
    }
    if (overlayFrame_) { content_->remove(*overlayFrame_); }
    overlayFrame_ = std::move(frame);
    overlay_ = std::move(overlay);
}
float List::row_width() const noexcept {
    return std::max(0.f, content_viewport().width - (reserveGutter_ ? scrollbar_gutter() : 0));
}
layout::Rect List::row_bounds(std::size_t index) const {
    if (index >= items_.count) { throw std::out_of_range("Invalid list index"); }
    return {0, static_cast<float>(top(index)), row_width(), static_cast<float>(top(index + 1) - top(index))};
}
void List::reveal(std::size_t index) {
    if (index >= items_.count) { throw std::out_of_range("Invalid list index"); }
    const auto y = top(index);
    const auto height = top(index + 1) - y;
    if (y < scroll_offset()) { set_scroll_offset(y); }
    else if (const auto page = content_viewport().height; y + height > scroll_offset() + page) {
        set_scroll_offset(y + std::min(height, double(page)) - page);
    }
}
bool List::activate_selected() {
    if (!current_ || ownerGone_ || !interactive()) { return false; }
    const auto current = selection_guard();
    const auto index = *current_;
    auto& row = realize(index);
    if (!current() || ownerGone_ || !row.interactive()) { return false; }
    auto command = row.command;
    if (!available(index) || !current() || ownerGone_ || current_ != index || !interactive()) { return false; }
    const auto alive = alive_;
    const auto generation = generation_;
    activated_.emit(index);
    if (command && current() && current_ == index) { command->execute(); }
    // The choice may have checked or cleared the row: show it, unless the list, its owner, or its rows went.
    if (*alive && !ownerGone_ && generation == generation_ && items_.checked) { refresh(index); }
    return true;
}
namespace {
constexpr std::uint64_t typeAheadWindowMs = 1000;
}
void List::clear_prefix() noexcept {
    prefix_.clear();
    if (!openingPopup_) { ++prefixRevision_; }
}
bool List::typing_ahead() const noexcept {
    return !prefix_.empty() && prefixFocus_ == focus_revision() &&
        GetTickCount64() - lastText_ <= typeAheadWindowMs;
}
void List::take_focus_from_row() {
    if (focused() || !focusable() || !contains_focus()) { return; }
    if (auto* w = host_window()) {
        if (w->focused()) { (void)w->focus_element(*this); }
        else { (void)w->elements().focus(this); }
    } else {
        (void)request_focus();
    }
}
bool List::type_ahead(std::wstring_view text) {
    if (!interactive() || text.empty() || !items_.count || text.front() < L' ' || text.front() == 0x7F) { return false; }
    const auto now = GetTickCount64();
    const auto initialFocusRev = focus_revision();
    if (now - lastText_ > typeAheadWindowMs || prefixFocus_ != initialFocusRev) { clear_prefix(); }
    if (prefix_.empty() && text == L" ") { return false; }
    const bool cycle = text.size() == 1 && prefix_ == text;
    const bool fresh = prefix_.empty() || cycle;
    if (!cycle) { prefix_.append(text); }
    lastText_ = now;
    prefixFocus_ = initialFocusRev;
    const std::wstring query = prefix_;
    const auto prefixVersion = ++prefixRevision_;
    const auto start = current_ ? (*current_ + (fresh ? 1 : 0)) % items_.count : 0;
    const bool startedWithFocus = contains_focus();
    const bool fromRow = !focused() && focusable() && startedWithFocus;
    const auto current = selection_guard();
    bool matched{};
    const auto finish = [&](std::size_t match) -> bool {
        const auto alive = alive_;
        const auto generation = generation_;
        if (!go_to(match)) { return false; }
        matched = true;
        if (*alive && generation_ == generation) {
            if (fromRow && focus_revision() == initialFocusRev) { take_focus_from_row(); }
            if (*alive && generation_ == generation && prefixRevision_ == prefixVersion && contains_focus()) {
                prefixFocus_ = focus_revision();
            }
        }
        return true;
    };
    const auto searchValid = [&] {
        return current() && prefixRevision_ == prefixVersion &&
            (!startedWithFocus || (focus_revision() == initialFocusRev && contains_focus()));
    };
    if (const auto find = items_.findPrefix) {
        const auto match = find(query, start);
        if (searchValid() && match && *match < items_.count) { (void)finish(*match); }
    } else {
        const auto labelAt = items_.label;
        auto i = start;
        do {
            auto label = labelAt(i);
            if (!searchValid()) { return true; }
            if (label.size() >= query.size() && query.size() <= INT_MAX &&
                CompareStringOrdinal(label.data(), static_cast<int>(query.size()), query.data(),
                                     static_cast<int>(query.size()), TRUE) == CSTR_EQUAL && finish(i)) {
                break;
            }
            if (!searchValid()) { return true; }
            i = (i + 1) % items_.count;
        } while (i != start);
    }
    if (!matched && current() && fromRow && prefixRevision_ == prefixVersion &&
        focus_revision() == initialFocusRev && contains_focus()) {
        const auto alive = alive_;
        const auto generation = generation_;
        take_focus_from_row();
        if (*alive && generation_ == generation && prefixRevision_ == prefixVersion && contains_focus()) {
            prefixFocus_ = focus_revision();
        }
    }
    return true;
}
bool List::tree_key(bool right) {
    // A menu's levels are only depth: its rows do not open or fold.
    if (!tree() || !current_ || menu_) { return false; }
    const auto index = *current_;
    const auto valid = selection_guard();
    const auto current = [&] { return valid() && current_ == index; };
    const bool fromRow = !focused() && focusable() && contains_focus();
    const auto focusRev = focus_revision();
    const auto expanded = items_.expanded;
    const auto open = expanded ? expanded(index) : std::nullopt;
    if (!current()) { return true; }
    if (open && *open != right) {
        if (fromRow && focus_revision() == focusRev) {
            take_focus_from_row();
            if (!current() || !enabled()) { return true; }
        }
        expand_.emit(index, right);
        return true;
    }
    std::size_t scanFrom = index;
    if (!right && peers_) {
        if (const auto* run = peers_->find(index)) {
            if (!run->parent) { return true; }
            if (!separator(run->parent - 1)) {
                const auto alive = alive_;
                const auto generation = generation_;
                go_to(run->parent - 1);
                if (*alive && generation_ == generation && fromRow && focus_revision() == focusRev) { take_focus_from_row(); }
                return true;
            }
            scanFrom = run->parent - 1;
        }
    }
    const auto readLevel = items_.level;
    if (!readLevel || (right && (!open || index + 1 == items_.count))) { return true; }
    const auto depth = readLevel(index);
    if (!current()) { return true; }
    if (right) {
        // Pass over separators and unavailable branches, without leaving this parent.
        auto nearest = std::numeric_limits<std::size_t>::max();
        for (auto child = index + 1; child < items_.count; ++child) {
            const auto level = readLevel(child);
            if (!current() || !enabled() || level <= depth) { break; }
            if (separator(child) || level > nearest) { continue; }
            nearest = level;
            const auto alive = alive_;
            const auto generation = generation_;
            if (go_to(child)) {
                if (*alive && generation_ == generation && fromRow && focus_revision() == focusRev) { take_focus_from_row(); }
                break;
            }
            if (!current() || !enabled()) { break; }
        }
        return true;
    }
    // The parent is the nearest non-separator row above at a shallower level.
    for (auto row = scanFrom; depth > 0 && row-- > 0;) {
        const auto parentDepth = readLevel(row);
        if (!current()) { return true; }
        if (parentDepth < depth && !separator(row)) {
            const auto alive = alive_;
            const auto generation = generation_;
            go_to(row);
            if (*alive && generation_ == generation && fromRow && focus_revision() == focusRev) { take_focus_from_row(); }
            break;
        }
    }
    return true;
}
void List::on_focus_changed(bool gained) {
    ScrollView::on_focus_changed(gained);
    if (!gained) {
        if (!contains_focus()) { clear_prefix(); }
        return;
    }
    if (!multiple_ || current_ || !focus_visible()) { return; }
    // Entering with the keyboard gives it a row to act on without selecting anything.
    if (const auto row = selected()) { set_current(row); return; }
    const auto current = selection_guard();
    for (std::size_t i = 0; i < items_.count; ++i) {
        const bool enabledRow = !separator(i) && available(i);
        if (!current() || current_) { return; }
        if (enabledRow) { set_current(i); return; }
    }
}
void List::on_capture_lost() noexcept {
    if (const auto pressed = std::exchange(menuPress_, std::nullopt); pressed && *pressed) {
        try { invalidate_row(**pressed); } catch (...) { LOG_CAUGHT_EXCEPTION(); }
    }
    ScrollView::on_capture_lost();
}
bool List::begin_menu_press(std::size_t index) {
    clear_prefix();
    const auto alive = alive_;
    const auto generation = generation_;
    if (!capture_pointer()) { return true; }
    if (!*alive || generation_ != generation || !interactive()) {
        if (*alive) { release_pointer(); }
        return true;
    }
    menuPress_ = Index{index};
    invalidate_row(index);
    if (current_ != index || !selected_row(index)) {
        move_to(index);
        if (!*alive || generation_ != generation) { return true; }
    }
    if (menuPress_ && *menuPress_) { invalidate_row(**menuPress_); }
    return true;
}
void List::hover_menu_row(std::size_t row) {
    if (current_ == row) { return; }
    const auto alive = alive_;
    const auto generation = generation_;
    if (available(row) && *alive && generation_ == generation && enabled()) {
        clear_prefix();
        move_to(row);
    }
}
List::Index List::menu_hit(layout::Point position) const noexcept {
    if (!hovered() || pointer_superseded() || claims_pointer(position)) { return std::nullopt; }
    for (const auto& child : rows_->children()) {
        if (child->hovered()) { return static_cast<const Row&>(*child).index; }
    }
    return std::nullopt;
}
bool List::on_pointer(const PointerEvent& e) {
    if (e.kind == PointerEvent::Kind::down) { clear_prefix(); }
    if (menuPress_) {
        if (e.kind == PointerEvent::Kind::move) {
            const auto alive = alive_;
            const auto generation = generation_;
            Index next;
            if (const auto row = menu_hit(e.position); row && !separator(*row) && available(*row)) {
                next = row;
            }
            if (!*alive || ownerGone_ || generation_ != generation || !menuPress_ || !enabled()) { return true; }
            if (*menuPress_ != next) {
                const auto previous = std::exchange(*menuPress_, next);
                if (previous) { invalidate_row(*previous); }
                if (next) { invalidate_row(*next); }
            }
            if (next && current_ != next) {
                clear_prefix();
                move_to(*next);
            }
            return true;
        }
        if (e.kind == PointerEvent::Kind::up && e.button == PointerEvent::Button::left) {
            const auto alive = alive_;
            const auto generation = generation_;
            const auto pressed = std::exchange(menuPress_, std::nullopt);
            if (*pressed) { invalidate_row(**pressed); }
            const auto target = menu_hit(e.position);
            release_pointer();
            if (!*alive || ownerGone_ || generation_ != generation || !target || !interactive() || separator(*target)) { return true; }
            if (!available(*target) || !*alive || ownerGone_ || generation_ != generation || !interactive()) { return true; }
            {
                const auto previous = std::exchange(choosing_, *target);
                const auto restore = wil::scope_exit([&] { if (*alive) { choosing_ = previous; } });
                if (!move_to(*target)) { return true; }
            }
            if (*alive && !ownerGone_ && generation_ == generation && current_ == *target) { activate_selected(); }
            return true;
        }
        return false;
    }
    return ScrollView::on_pointer(e);
}
bool List::on_key(const KeyEvent& e) {
    // Enter and Space choose in a list, also while no row is current.
    const bool chooses = focused() && e.down && !e.alt && !e.control && !e.shift && (e.key == VK_RETURN || e.key == VK_SPACE);
    return navigate(e) || chooses;
}
bool List::navigate(const KeyEvent& e) {
    if (!interactive() || !e.down || e.alt || (!multiple_ && (e.control || e.shift)) || !items_.count) { return false; }
    if (e.key == VK_SPACE && !e.control && !e.shift && typing_ahead()) { return true; }
    const bool fromRow = !focused() && focusable() && contains_focus();
    const auto focusRev = focus_revision();
    if (multiple_ && e.control && !e.shift && e.key == 'A') {
        clear_prefix();
        if (!(e.keyData & (1L << 30))) {
            const auto alive = alive_;
            const auto generation = generation_;
            select_range(0, items_.count - 1, false, {});
            if (*alive && generation_ == generation && fromRow && focus_revision() == focusRev) { take_focus_from_row(); }
        }
        return true;
    }
    if (multiple_ && e.key == VK_SPACE) {
        clear_prefix();
        if (e.keyData & (1L << 30)) { return true; }
        return current_ && move_to(*current_, e.shift, e.control);
    }
    if ((e.control || e.shift) && (e.key == VK_RETURN || e.key == VK_LEFT || e.key == VK_RIGHT)) { return false; }
    // A key held down repeats: only its first press chooses, so the key that opened a menu, or
    // chose once, does not go on choosing.
    if (e.key == VK_RETURN || e.key == VK_SPACE) {
        clear_prefix();
        return (e.keyData & (1L << 30)) ? true : activate_selected();
    }
    const auto last = items_.count - 1;
    bool backwards = e.key == VK_UP || e.key == VK_PRIOR || e.key == VK_END;
    std::size_t candidate{};
    switch (e.key) {
    case VK_HOME: candidate = 0; break;
    case VK_END: candidate = last; break;
    case VK_DOWN: candidate = current_ ? std::min(last, *current_ + 1) : 0; break;
    case VK_UP: candidate = current_ ? *current_ - std::min<std::size_t>(*current_, 1) : last; break;
    case VK_NEXT:
        // A page on: the row a viewport's height below the top of this one, at least the next.
        candidate = !current_ ? 0 : std::min(last, std::max(*current_ + 1,
            row_at(top(*current_) + content_viewport().height).value_or(last)));
        break;
    case VK_PRIOR:
        // A page back: the first row that starts within a viewport's height above this one.
        candidate = !current_ ? last : std::min(*current_ - std::min<std::size_t>(*current_, 1),
            rows_before(top(*current_) - content_viewport().height));
        break;
    case VK_RIGHT: case VK_LEFT: {
        const auto alive = alive_;
        const bool handled = tree_key(e.key == VK_RIGHT);
        if (*alive && handled) { clear_prefix(); }
        return handled;
    }
    default: return false;
    }
    clear_prefix();
    const auto target = candidate;
    const auto pageFrom = e.key == VK_NEXT || e.key == VK_PRIOR ? current_ : std::nullopt;
    for (;;) {
        const auto alive = alive_;
        const auto generation = generation_;
        const bool enabledRow = available(candidate);
        if (!*alive || generation_ != generation || !enabled()) { return false; }
        if (enabledRow && !separator(candidate)) {
            if (e.control && !e.shift) {
                if (!anchor_) { anchor_ = current_.value_or(candidate); }
                set_current(candidate);
            } else { move_to(candidate, e.shift, e.control); }
            if (*alive && generation_ == generation && current_ == candidate) {
                if (!(focus_revision() != focusRev && contains_focus() && !focused())) {
                    reveal(candidate);
                    if (e.key == VK_HOME || e.key == VK_UP || e.key == VK_PRIOR) {
                        // Keep the separator above a group with its first item when both fit.
                        auto first = candidate;
                        while (first && separator(first - 1) && top(candidate + 1) - top(first - 1) <= content_viewport().height) { --first; }
                        if (top(first) < scroll_offset()) { set_scroll_offset(top(first)); }
                    }
                }
                if (fromRow && focus_revision() == focusRev) { take_focus_from_row(); }
            }
            return true;
        }
        if (backwards ? candidate == 0 : candidate == last) {
            // No choice at or beyond the page target. Look back within the page, stopping at the starting row.
            if (!pageFrom || target == *pageFrom) { return true; }
            candidate = target;
            backwards = !backwards;
        }
        if (backwards) { --candidate; } else { ++candidate; }
        if (candidate == pageFrom) { return true; }
    }
}
}
