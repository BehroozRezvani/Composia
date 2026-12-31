#include <composia/Element.hpp>
#include "support/TestSupport.hpp"
#include <cmath>

using namespace composia;
using testing::require;
using Kind = ElementLayout::Kind;
using layout::Axis;

namespace {
class Probe : public Element {
public:
    using Element::Element;
    std::function<bool(const PointerEvent&)> pointer;
    std::function<void(bool)> hoverChanged;
    void on_hover_changed(bool value) override { if (hoverChanged) { hoverChanged(value); } }
    std::function<bool(const KeyEvent&)> key;
    std::function<bool(const ContextMenuEvent&)> menu;
    mutable unsigned measures{};
    std::vector<bool> focusChanges;
    void on_focus_changed(bool value) override { focusChanges.push_back(value); }

    layout::Size measure_content(layout::Size available) const override {
        ++measures;
        return Element::measure_content(available);
    }
    bool on_pointer(const PointerEvent& e) override { return pointer && pointer(e); }
    bool on_key(const KeyEvent& e) override { return key && key(e); }
    bool on_context_menu(const ContextMenuEvent& e) override { return menu && menu(e); }
};

auto leaf(float w, float h) {
    auto child = std::make_shared<Probe>();
    child->set_preferred_size({w, h});
    return child;
}

bool same(layout::Rect a, layout::Rect b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

void flex_measurement() {
    auto toolbar = std::make_shared<Element>(ElementLayout{Kind::flex, Axis::horizontal, 8});
    auto label = leaf(480, 30);
    auto action = leaf(120, 30);
    toolbar->add(label);
    toolbar->add(action);
    ElementTree tools(toolbar);
    tools.set_viewport({400, 32});
    tools.update_layout();
    require(action->bounds().width < 120, "Flex no longer shrinks all items by default");
    action->set_flex_shrink(false);
    tools.update_layout();
    require(label->bounds().width == 272 && action->bounds().width == 120, "Label squeezed a reserved action");
    tools.set_viewport({80, 32});
    tools.update_layout();
    require(label->bounds().width == 0 && action->bounds().width == 72, "Reserved item exceeded available space");
    action->set_collapsed(true);
    tools.update_layout();
    require(label->bounds().width == 80, "Collapsed child reserved flex space");

    auto row = std::make_shared<Element>(ElementLayout{Kind::flex, Axis::horizontal});
    auto sidebar = leaf(40, 20);
    auto reader = std::make_shared<Element>(ElementLayout{Kind::scroll});
    auto text = leaf(60, 180);
    reader->add(text);
    reader->set_flex_grow(1);
    row->add(sidebar);
    row->add(reader);
    ElementTree tree(row);
    tree.set_viewport({160, 160});
    tree.update_layout();
    text->measures = 0;
    sidebar->set_preferred_size({40, 30});
    tree.update_layout();
    require(!text->measures && reader->bounds().width == 120, "Changing the sidebar remeasured the reader");
    sidebar->set_preferred_size({50, 30});
    tree.update_layout();
    require(text->measures == 1 && text->bounds().width == 110, "The reader missed its new allocation");
    text->set_preferred_size({200, 180});
    tree.update_layout();
    require(sidebar->bounds().width == 32 && reader->bounds().width == 128, "Flex kept a dirty child's old basis");

    // Both containers have the same cross size, but one wants a width and the other a height.
    auto column = std::make_shared<Element>(ElementLayout{Kind::flex, Axis::vertical});
    column->add(leaf(10, 10));
    ElementTree other(column);
    other.set_viewport({160, 160});
    other.update_layout();
    row->remove(*sidebar);
    column->add(sidebar);
    other.update_layout();
    require(sidebar->bounds().height == 30, "Reparenting reused a width as a height");
    column->set_layout({Kind::flex, Axis::horizontal});
    other.update_layout();
    require(sidebar->bounds().width == 50, "Turning a column into a row kept the old bases");
}

int arrangement(const testing::Options&) {
    flex_measurement();
    auto root = std::make_shared<Element>(ElementLayout{Kind::stack, Axis::vertical, 4});
    auto flex = std::make_shared<Element>(ElementLayout{Kind::flex, Axis::horizontal, 4});
    auto grid = std::make_shared<Element>(ElementLayout{.kind = Kind::grid, .gap = 2, .columns = 2});
    auto a = leaf(20, 10), b = leaf(40, 8);
    a->set_flex_grow(1);
    b->set_flex_grow(3);
    flex->add(a);
    flex->add(b);
    for (float h : {3.f, 8.f, 12.f}) { grid->add(leaf(10, h)); }
    root->add(flex);
    root->add(grid);
    ElementTree tree(root);
    tree.set_viewport({104, 90});
    tree.update_layout();
    require(same(a->bounds(), {0, 0, 30, 10}) && same(b->bounds(), {34, 0, 70, 10}), "Flex weighted growth");
    require(same(grid->bounds(), {0, 14, 104, 22}), "Nested stack intrinsic height");
    require(same(grid->children()[0]->bounds(), {0, 0, 51, 8}) &&
        same(grid->children()[2]->bounds(), {0, 10, 51, 12}), "Grid row heights and column gaps");
    tree.set_viewport({34, 20});
    tree.update_layout();
    require(same(b->bounds(), {14, 0, 20, 10}), "Flex proportional shrink");
    require(grid->bounds().height == 6 && tree.hit_test({32, 20}) == nullptr, "Stack overflow or half-open viewport");
    auto clipped = grid->children()[2];
    require(clipped->viewport_bounds().y >= 20 && clipped->viewport_bounds(true).height == 0,
        "Screen geometry exposed a fully clipped row");
    clipped->set_focusable(true);
    require(!tree.focus(clipped.get()), "Fully clipped grid row took focus");
    flex->set_layout({Kind::stack, Axis::horizontal, 1});
    require(tree.hit_test({21, 0}) == b.get() && b->bounds().width == 13, "Replacing a layout left stale hit bounds");

    // Padding insets the children, and an element's intrinsic size includes it.
    auto padded = std::make_shared<Element>(ElementLayout{.kind = Kind::stack, .gap = 2, .padding = {10, 5, 20, 15}});
    auto first = leaf(30, 10), second = leaf(30, 6);
    padded->add(first);
    padded->add(second);
    auto bare = std::make_shared<Element>(ElementLayout{.padding = layout::Insets::all(7)});
    auto paddedColumn = std::make_shared<Element>(ElementLayout{Kind::stack});
    paddedColumn->add(padded);
    paddedColumn->add(bare);
    ElementTree paddedTree(paddedColumn);
    paddedTree.set_viewport({100, 100});
    paddedTree.update_layout();
    require(same(padded->bounds(), {0, 0, 100, 38}) && same(first->bounds(), {10, 5, 70, 10}) &&
        same(second->bounds(), {10, 17, 70, 6}), "Padding did not inset the children or add to the intrinsic height");
    require(same(bare->bounds(), {0, 38, 100, 14}), "An element without children was not as tall as its padding");
    require(paddedTree.hit_test({5, 8}) == padded.get() && paddedTree.hit_test({12, 8}) == first.get(),
        "Hit-testing in the padding reached a child");
    padded->remove(*second);
    padded->set_layout({.kind = Kind::scroll, .viewportLength = 20.f, .padding = {0, 4, 0, 4}});
    first->set_preferred_size({30, 40});
    paddedTree.update_layout();
    require(padded->bounds().height == 28 && first->bounds().y == 4 && padded->scroll_limit() == 20,
        "A scroll viewport did not scroll its content inside the padding");
    require(testing::throws<std::invalid_argument>([&] { padded->set_layout({.padding = {-1, 0, 0, 0}}); }), "Negative padding was accepted");

    for (auto axis : {Axis::vertical, Axis::horizontal}) {
        auto scroller = std::make_shared<Element>(ElementLayout{.kind = Kind::scroll, .axis = axis, .padding = {10, 6, 20, 14}});
        auto stack = std::make_shared<Element>(ElementLayout{Kind::stack, axis});
        scroller->add(stack);
        for (int i = 0; i < 10; ++i) {
            auto row = std::make_shared<Element>();
            row->set_preferred_size({30, 30});
            row->set_focusable(true);
            stack->add(row);
        }
        ElementTree paddedScroll{scroller};
        paddedScroll.set_viewport({120, 120});
        require(paddedScroll.focus(stack->children().back().get()) && scroller->scroll_offset() == (axis == Axis::vertical ? 200 : 210),
            "Focus left the last item in the trailing padding");
        paddedScroll.update_layout();
        require(paddedScroll.hit_test({12, 4}) == scroller.get() && paddedScroll.hit_test({5, 12}) == scroller.get(),
            "Scrolled content intercepted a pointer in the padding");
        require(paddedScroll.focus(stack->children().front().get()) && scroller->scroll_offset() == 0,
            "Focus left the first item in the leading padding");
    }

    class Wrapping : public Element {
        layout::Size measure_content(layout::Size available) const override {
            const float width = std::clamp(available.width, 1.f, 80.f);
            return {width, 10 * std::ceil(80 / width)};
        }
    };
    auto wrap = std::make_shared<Wrapping>();
    auto line = std::make_shared<Element>(ElementLayout{Kind::flex, Axis::horizontal});
    line->add(wrap);
    line->add(leaf(80, 8));
    auto column = std::make_shared<Element>(ElementLayout{Kind::stack});
    column->add(line);
    ElementTree wrapping(column);
    wrapping.set_viewport({80, 100});
    wrapping.update_layout();
    require(same(wrap->bounds(), {0, 0, 40, 20}), "Flex failed to remeasure at the allocated width");
    wrapping.set_viewport({160, 100});
    wrapping.update_layout();
    require(same(wrap->bounds(), {0, 0, 80, 10}), "Parent retained stale wrapped height after resize");

    // With no width limit the line needs its original height, before the text wrapped.
    column->set_layout({Kind::overlay});
    wrapping.set_viewport({80, 100});
    wrapping.update_layout();
    require(line->desired_size().height == 20, "Narrow row did not wrap");
    column->set_layout({Kind::scroll, Axis::horizontal});
    wrapping.update_layout();
    require(line->desired_size().height == 10, "Unbounded flex kept the allocated breadth");

    class Fallible : public Element {
    public:
        mutable bool fail{};
        layout::Size measure_content(layout::Size available) const override {
            if (available.height == 30 && std::exchange(fail, false)) { throw std::runtime_error("measure"); }
            return Element::measure_content(available);
        }
    };
    auto item = std::make_shared<Fallible>();
    item->set_preferred_size({40, 60});
    auto panel = std::make_shared<Element>();
    panel->add(item);
    auto stack = std::make_shared<Element>(ElementLayout{Kind::stack});
    stack->add(panel);
    ElementTree retry(stack);
    retry.set_viewport({80, 50});
    retry.update_layout();
    item->fail = true;
    retry.set_viewport({80, 30});
    require(testing::throws<std::runtime_error>([&] { retry.update_layout(); }), "Custom measurement failure was lost");
    retry.update_layout();
    require(item->bounds().height == 30, "Retry skipped an interrupted arrange at the same size");

    // A failure can leave the first child's basis measured for a different cross size.
    class Square : public Element {
        layout::Size measure_content(layout::Size available) const override {
            return {available.height, available.height};
        }
    };
    auto boxes = std::make_shared<Element>(ElementLayout{Kind::flex, Axis::horizontal});
    auto square = std::make_shared<Square>();
    auto fallible = std::make_shared<Fallible>();
    fallible->set_preferred_size({40, 60});
    boxes->add(square);
    boxes->add(fallible);
    ElementTree squares(boxes);
    squares.set_viewport({120, 50});
    squares.update_layout();
    fallible->fail = true;
    squares.set_viewport({120, 30});
    require(testing::throws<std::runtime_error>([&] { squares.update_layout(); }), "Failed flex measurement was lost");
    squares.set_viewport({120, 50});
    squares.update_layout();
    require(square->bounds().width == 50, "Flex reused a partial set of bases after a failed measure");

    // The stack measures at the row's height, then arranges at its own. A failure there
    // must leave the row ready to pick up a change inside the stack before the retry.
    auto lineOfBoxes = std::make_shared<Element>(ElementLayout{Kind::flex, Axis::horizontal});
    auto group = std::make_shared<Element>(ElementLayout{Kind::stack, Axis::horizontal});
    group->set_align(layout::Align::start);
    auto box = std::make_shared<Fallible>();
    box->set_preferred_size({40, 30});
    group->add(box);
    lineOfBoxes->add(group);
    ElementTree interrupted(lineOfBoxes);
    interrupted.set_viewport({120, 50});
    box->fail = true;
    require(testing::throws<std::runtime_error>([&] { interrupted.update_layout(); }), "Nested arrange did not fail");
    box->set_preferred_size({70, 30});
    interrupted.update_layout();
    require(group->bounds().width == 70, "Retry reused a basis from before a failed arrange");

    require(testing::throws<std::invalid_argument>([&] { grid->add(root); }), "Attached root accepted as a child");
    require(testing::throws<std::invalid_argument>([&] { root->add(b); }), "Child attached twice");
    require(testing::throws<std::invalid_argument>([&] { flex->set_layout({Kind::scroll}); }), "Scroll with multiple children");
    require(testing::throws<std::invalid_argument>([&] { b->set_flex_grow(-1); }), "Negative flex weight");
    require(testing::throws<std::invalid_argument>([&] { tree.set_viewport({INFINITY, 100}); }), "Infinite viewport");
    require(testing::throws<std::invalid_argument>([&] { grid->set_layout({.kind = Kind::grid, .columns = 0}); }), "Grid with no columns");
    auto detached = std::make_shared<Element>();
    auto branch = std::make_shared<Element>();
    detached->add(branch);
    require(testing::throws<std::invalid_argument>([&] { branch->add(detached); }), "Detached cycle accepted");
    detached.reset();
    require(branch->parent() == nullptr, "Child outliving its parent still points to it");
    return 0;
}

// The pointer's shape: an element's own, its parent's when it has none, a part's own through
// cursor_at, none from a disabled element, and the captured element's wherever the pointer is.
class Link final : public Element {
public:
    Link() { set_preferred_size({40, 20}); }
private:
    std::optional<Cursor> cursor_at(layout::Point local) const override {
        return local.x < 20 ? std::optional{Cursor::hand} : std::nullopt;
    }
};

class Grabber final : public Element {
public:
    Grabber() { set_preferred_size({40, 20}); }
    using Element::capture_pointer;
    using Element::release_pointer;
};

int cursors(const testing::Options&) {
    auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack, layout::Axis::horizontal});
    auto text = leaf(40, 20), inner = leaf(10, 10);
    auto plain = std::make_shared<Grabber>();
    auto link = std::make_shared<Link>();
    root->add(text);
    root->add(plain);
    root->add(link);
    plain->add(inner);
    ElementTree tree(root);
    tree.set_viewport({120, 20});
    require(tree.cursor_at({5, 5}) == Cursor::arrow, "No shape set is not the arrow");
    text->set_cursor(Cursor::text);
    root->set_cursor(Cursor::help);
    require(tree.cursor_at({5, 5}) == Cursor::text && tree.cursor_at({45, 5}) == Cursor::help && tree.cursor_at({42, 2}) == Cursor::help,
        "An element's own shape or its parent's");
    require(tree.cursor_at({85, 5}) == Cursor::hand && tree.cursor_at({105, 5}) == Cursor::help, "A part's shape through cursor_at");
    text->set_enabled(false);
    require(tree.cursor_at({5, 5}) == Cursor::help, "A disabled element kept its shape");
    text->set_enabled(true);
    text->set_cursor(std::nullopt);
    plain->set_cursor(Cursor::resize_horizontal);
    require(plain->capture_pointer(), "Capture");
    require(tree.cursor_at({5, 5}) == Cursor::resize_horizontal, "The captured element's shape did not follow the pointer");
    plain->release_pointer();
    require(tree.cursor_at({5, 5}) == Cursor::help, "Releasing the capture kept its shape");
    return 0;
}

// Layout hooks: an element observing layout hears of it once bounds are final, may change the
// layout (another pass follows) or move the focus (it moves once layout settles), and a hook
// that never lets layout settle stops after a bounded number of passes. A canvas keeps its
// children at their offsets and measured sizes.
class Watcher final : public Element {
public:
    Watcher() { observe_layout(); set_preferred_size({30, 10}); }
    std::function<void()> hook;
    int calls{};
private:
    void on_layout_updated() override { ++calls; if (hook) { hook(); } }
};

int layout_hooks(const testing::Options&) {
    auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
    auto watcher = std::make_shared<Watcher>();
    auto target = leaf(30, 10);
    target->set_focusable(true);
    root->add(watcher);
    root->add(target);
    ElementTree tree(root);
    tree.set_viewport({100, 100});
    tree.update_layout();
    require(watcher->calls >= 1, "A layout observer did not hear of layout");

    // A hook that changes the layout: another pass follows, with the new size.
    bool grown = false;
    watcher->hook = [&] { if (!grown) { grown = true; watcher->set_preferred_size({30, 40}); } };
    watcher->set_preferred_size({30, 20});
    tree.update_layout();
    require(grown && target->bounds().y == 40, "The layout a hook changed was not laid out again");

    // A hook that moves the focus: it moves once the layout settles.
    watcher->hook = [&] { (void)tree.focus(target.get()); };
    watcher->set_preferred_size({30, 12});
    tree.update_layout();
    require(target->focused() && tree.focused() == target.get(), "A focus move from a layout hook was lost");

    // Clearing focus from a layout hook cancels an earlier hook's deferred focus request.
    tree.focus(nullptr);
    watcher->hook = [&] {
        (void)tree.focus(target.get());
        (void)tree.focus(nullptr);
    };
    watcher->set_preferred_size({30, 14});
    tree.update_layout();
    require(!target->focused() && tree.focused() == nullptr, "focus(nullptr) during layout kept an earlier pending focus");

    // A hook that never lets layout settle: update_layout still returns, even when requesting focus.
    float height = 10;
    unsigned passes{};
    tree.focus(nullptr);
    watcher->hook = [&] {
        ++passes;
        height = height == 10 ? 11 : 10;
        watcher->set_preferred_size({30, height});
        (void)tree.focus(target.get());
    };
    watcher->set_preferred_size({30, 13});
    tree.update_layout();
    require(passes == 16 && !target->focused() && tree.focused() == nullptr,
        "Deferred focus bypassed the layout pass limit or applied before layout settled");
    watcher->hook = nullptr;
    tree.update_layout();

    // A canvas: children at their offsets, at their measured size.
    auto canvas = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::canvas});
    canvas->set_preferred_size({100, 100});
    auto placed = leaf(20, 15);
    placed->set_offset({30, 40});
    canvas->add(placed);
    ElementTree canvasTree(canvas);
    canvasTree.set_viewport({100, 100});
    canvasTree.update_layout();
    const auto box = placed->viewport_bounds();
    require(box.x == 30 && box.y == 40 && box.width == 20 && box.height == 15, "A canvas child left its offset or measured size");
    return 0;
}

int clipping(const testing::Options&) {
    auto root = std::make_shared<Element>();
    auto child = std::make_shared<Element>(), content = std::make_shared<Element>();
    root->add(child);
    child->add(content);
    ElementTree tree(root);
    tree.set_viewport({80, 60});
    (void)tree.take_dirty_bounds();
    child->set_clip(layout::Rect{5, 10, 40, 20});
    require(tree.hit_test({8, 15}) == content.get() && tree.hit_test({8, 32}) == root.get(), "Clipped hit area");
    require(same(content->viewport_bounds(), {0, 0, 80, 60}) && same(content->viewport_bounds(true), {5, 10, 40, 20}),
        "Clipping changed layout or failed to clip a descendant");
    require(tree.take_dirty_bounds() == layout::Rect{0, 0, 80, 60}, "Clipping did not damage the old pixels");
    content->invalidate();
    require(tree.take_dirty_bounds() == layout::Rect{5, 10, 40, 20}, "Clipped descendant damaged outside its clip");
    child->set_clip(std::nullopt);
    require(tree.hit_test({8, 32}) == content.get(), "Clearing the clip did not restore input");
    return 0;
}

int routing(const testing::Options&) {
    struct Captor : Probe {
        using Element::capture_pointer;
        using Element::release_pointer;
        std::function<void()> lost;
        void on_capture_lost() noexcept override { if (lost) { lost(); } }
    };
    for (int change : {0, 1, 2, 3}) {
        auto panel = std::make_shared<Element>();
        auto first = std::make_shared<Captor>(), next = std::make_shared<Captor>(), last = std::make_shared<Captor>();
        panel->add(first); panel->add(next); panel->add(last);
        ElementTree tree(panel);
        tree.set_viewport({100, 100});
        tree.update_layout();
        bool moved{};
        last->pointer = [&](const PointerEvent&) { moved = true; return true; };
        first->lost = [&] {
            if (change == 0) { next->set_enabled(false); }
            if (change == 1) { next->set_collapsed(true); }
            if (change == 2) { panel->remove(*next); }
            if (change == 3) { last->capture_pointer(); }
        };
        require(first->capture_pointer() && !next->capture_pointer(), "Capture changed during its transfer");
        tree.pointer({PointerEvent::Kind::move, {8, 8}});
        require(moved, "An invalid capture swallowed a move");
        last->release_pointer();
    }
    {
        // Collapsing a hovered sibling during on_layout_updated must not drop Kind::up for the captured element.
        auto panel = std::make_shared<Element>(ElementLayout{Kind::stack, Axis::horizontal});
        auto hovered = leaf(50, 50);
        auto captured = std::make_shared<Captor>();
        captured->set_preferred_size({50, 50});
        auto watcher = std::make_shared<Watcher>();
        panel->add(hovered);
        panel->add(captured);
        panel->add(watcher);
        ElementTree tree(panel);
        tree.set_viewport({150, 50});
        tree.update_layout();
        unsigned ups{};
        captured->pointer = [&](const PointerEvent& e) {
            if (e.kind == PointerEvent::Kind::down) { return captured->capture_pointer(); }
            if (e.kind == PointerEvent::Kind::up) { ++ups; captured->release_pointer(); return true; }
            return false;
        };
        require(tree.pointer({PointerEvent::Kind::down, {60, 10}, PointerEvent::Button::left}), "Capture press failed");
        tree.pointer({PointerEvent::Kind::move, {10, 10}});
        require(hovered->hovered(), "Sibling was not hovered under capture");
        watcher->hook = [&] { hovered->set_collapsed(true); };
        watcher->set_preferred_size({40, 10});
        require(tree.pointer({PointerEvent::Kind::up, {10, 10}, PointerEvent::Button::left}) && ups == 1,
            "Collapsing a hovered element during layout dropped pointer release for the captured element");

        // After hovered collapsed, captured occupies [0, 50). Verify ordinary moves reach it first.
        unsigned moves{};
        captured->pointer = [&](const PointerEvent& e) {
            if (e.kind == PointerEvent::Kind::move) { ++moves; return true; }
            return false;
        };
        watcher->hook = nullptr;
        require(tree.pointer({PointerEvent::Kind::move, {10, 10}}) && moves == 1,
            "Ordinary move did not reach the shifted element");

        // A nested pointer_leave during layout still supersedes the outer pointer event and leaves nothing hovered.
        moves = 0;
        watcher->hook = [&] { tree.pointer_leave(); };
        watcher->set_preferred_size({35, 10});
        require(!tree.pointer({PointerEvent::Kind::move, {10, 10}}) && !moves &&
            !captured->hovered() && !panel->hovered(),
            "Nested pointer_leave during layout did not supersede the outer event");

        // A nested pointer dispatch during layout supersedes the outer pointer event (delivered once).
        moves = 0;
        bool nestedSent{};
        watcher->hook = [&] {
            if (!std::exchange(nestedSent, true)) { tree.pointer({PointerEvent::Kind::move, {10, 10}}); }
        };
        watcher->set_preferred_size({30, 10});
        require(!tree.pointer({PointerEvent::Kind::move, {10, 10}}) && moves == 1,
            "Nested pointer dispatch during layout delivered the superseded outer event");

        // A nested release during hover enter supersedes the outer press, even for a right press (no press-focus).
        watcher->hook = nullptr;
        for (const auto button : {PointerEvent::Button::left, PointerEvent::Button::right}) {
            tree.pointer_leave();
            unsigned downs{}, releases{};
            captured->pointer = [&](const PointerEvent& e) {
                if (e.kind == PointerEvent::Kind::down) { ++downs; return captured->capture_pointer(); }
                if (e.kind == PointerEvent::Kind::up) { ++releases; return true; }
                return false;
            };
            bool sentOnHover{};
            captured->hoverChanged = [&](bool inside) {
                if (inside && !std::exchange(sentOnHover, true)) {
                    tree.pointer({PointerEvent::Kind::up, {10, 10}, button});
                }
            };
            require(!tree.pointer({PointerEvent::Kind::down, {10, 10}, button}) &&
                !downs && releases == 1,
                "Nested release during hover enter did not supersede the outer press");
            captured->hoverChanged = nullptr;
        }

        // A nested move during hover enter of a captured release must still deliver the release,
        // without duplicating a nested release or misrouting to a replacement capture.
        hovered->set_collapsed(false);
        tree.update_layout();
        tree.pointer_leave();
        {
            unsigned siblingMoves{}, captorUps{};
            hovered->pointer = [&](const PointerEvent& e) {
                if (e.kind == PointerEvent::Kind::move) { ++siblingMoves; return true; }
                return false;
            };
            captured->pointer = [&](const PointerEvent& e) {
                if (e.kind == PointerEvent::Kind::down) { return captured->capture_pointer(); }
                if (e.kind == PointerEvent::Kind::up) { ++captorUps; captured->release_pointer(); return true; }
                return false;
            };
            require(tree.pointer({PointerEvent::Kind::down, {60, 10}, PointerEvent::Button::left}), "Capture press failed");
            bool movedOnEnter{};
            hovered->hoverChanged = [&](bool inside) {
                if (inside && !std::exchange(movedOnEnter, true)) {
                    tree.pointer({PointerEvent::Kind::move, {11, 10}});
                }
            };
            require(tree.pointer({PointerEvent::Kind::up, {10, 10}, PointerEvent::Button::left}) && captorUps == 1,
                "Nested move during hover enter swallowed the captured release");
            hovered->hoverChanged = nullptr;
            siblingMoves = 0;
            require(tree.pointer({PointerEvent::Kind::move, {11, 10}}) && siblingMoves == 1,
                "Subsequent movement did not reach the sibling after captured release");

            // An unrelated mouse button event during hover enter must not strand a left-button capture.
            tree.pointer_leave();
            captorUps = 0;
            captured->pointer = [&](const PointerEvent& e) {
                if (e.button != PointerEvent::Button::left) { return false; }
                if (e.kind == PointerEvent::Kind::down) { return captured->capture_pointer(); }
                if (e.kind == PointerEvent::Kind::up) { ++captorUps; captured->release_pointer(); return true; }
                return false;
            };
            require(tree.pointer({PointerEvent::Kind::down, {60, 10}, PointerEvent::Button::left}), "Other-button press failed");
            bool sentRight{};
            hovered->hoverChanged = [&](bool inside) {
                if (inside && !std::exchange(sentRight, true)) {
                    tree.pointer({PointerEvent::Kind::down, {10, 10}, PointerEvent::Button::right});
                }
            };
            require(tree.pointer({PointerEvent::Kind::up, {10, 10}, PointerEvent::Button::left}) && captorUps == 1,
                "An unrelated button press during hover enter stranded the captured release");
            hovered->hoverChanged = nullptr;
            siblingMoves = 0;
            require(tree.pointer({PointerEvent::Kind::move, {11, 10}}) && siblingMoves == 1,
                "Subsequent movement did not reach the sibling after other-button release");

            // Losing capture during layout without nested input still updates hover to the pointer's target.
            tree.pointer_leave();
            unsigned siblingUps{};
            hovered->pointer = [&](const PointerEvent& e) {
                if (e.kind == PointerEvent::Kind::up) { ++siblingUps; return true; }
                if (e.kind == PointerEvent::Kind::move) { ++siblingMoves; return true; }
                return false;
            };
            require(tree.pointer({PointerEvent::Kind::down, {60, 10}, PointerEvent::Button::left}) && captured->hovered(),
                "Capture-loss layout press failed");
            watcher->hook = [&] { captured->set_enabled(false); };
            watcher->set_preferred_size({28, 10});
            require(!tree.pointer({PointerEvent::Kind::up, {10, 10}, PointerEvent::Button::left}) &&
                !siblingUps && hovered->hovered() && !captured->hovered(),
                "Capture loss during layout left stale hover or misrouted the release");
            watcher->hook = nullptr;
            captured->set_enabled(true);
            hovered->set_collapsed(true);
            tree.update_layout();
            require(captured->hovered() && !hovered->hovered(),
                "Pointer position was lost after capture loss during layout");
            hovered->set_collapsed(false);
            tree.update_layout();

            // A nested release during hover enter must not deliver a duplicate release.
            tree.pointer_leave();
            captorUps = 0;
            captured->pointer = [&](const PointerEvent& e) {
                if (e.kind == PointerEvent::Kind::down) { return captured->capture_pointer(); }
                if (e.kind == PointerEvent::Kind::up) { ++captorUps; return true; } // Intentionally keeps capture.
                return false;
            };
            require(tree.pointer({PointerEvent::Kind::down, {60, 10}, PointerEvent::Button::left}), "Duplicate-up press failed");
            bool nestedUp{};
            hovered->hoverChanged = [&](bool inside) {
                if (inside && !std::exchange(nestedUp, true)) {
                    tree.pointer({PointerEvent::Kind::up, {10, 10}, PointerEvent::Button::left});
                }
            };
            require(!tree.pointer({PointerEvent::Kind::up, {10, 10}, PointerEvent::Button::left}) && captorUps == 1,
                "Nested release during hover enter delivered a duplicate release");
            hovered->hoverChanged = nullptr;
            captured->release_pointer();

            // A replacement capture taken during hover enter (with or without a nested move)
            // must not receive the stale outer release.
            auto replacement = std::make_shared<Captor>();
            replacement->set_preferred_size({20, 50});
            panel->add(replacement);
            tree.update_layout();
            for (const bool withNestedMove : {false, true}) {
                tree.pointer_leave();
                unsigned replacementUps{}, replacementMoves{};
                replacement->pointer = [&](const PointerEvent& e) {
                    if (e.kind == PointerEvent::Kind::up) { ++replacementUps; replacement->release_pointer(); return true; }
                    if (e.kind == PointerEvent::Kind::move) { ++replacementMoves; return true; }
                    return false;
                };
                captured->pointer = [&](const PointerEvent& e) {
                    if (e.kind == PointerEvent::Kind::down) { return captured->capture_pointer(); }
                    return false;
                };
                require(tree.pointer({PointerEvent::Kind::down, {60, 10}, PointerEvent::Button::left}), "Replacement press failed");
                bool replaced{};
                hovered->hoverChanged = [&](bool inside) {
                    if (inside && !std::exchange(replaced, true)) {
                        require(replacement->capture_pointer(), "Replacement capture failed");
                        if (withNestedMove) { tree.pointer({PointerEvent::Kind::move, {11, 10}}); }
                    }
                };
                require(!tree.pointer({PointerEvent::Kind::up, {10, 10}, PointerEvent::Button::left}) && !replacementUps,
                    "Stale outer release was delivered to a replacement capture");
                hovered->hoverChanged = nullptr;
                replacementMoves = 0;
                require(tree.pointer({PointerEvent::Kind::move, {11, 10}}) && replacementMoves == 1,
                    "Replacement capture was lost after stale outer release");
                replacement->release_pointer();
            }
        }

        struct FocusSupersede : Captor {
            std::function<void(bool)> focusHook;
            void on_focus_changed(bool value) override {
                Captor::on_focus_changed(value);
                if (focusHook) { focusHook(value); }
            }
        };
        auto focusTarget = std::make_shared<FocusSupersede>();
        focusTarget->set_preferred_size({50, 50});
        focusTarget->set_focusable(true);
        ElementTree focusTree(focusTarget);
        focusTree.set_viewport({50, 50});
        focusTree.update_layout();
        unsigned focusDowns{}, focusUps{};
        focusTarget->pointer = [&](const PointerEvent& e) {
            if (e.kind == PointerEvent::Kind::down) { ++focusDowns; return focusTarget->capture_pointer(); }
            if (e.kind == PointerEvent::Kind::up) { ++focusUps; return true; }
            return false;
        };
        bool sentOnFocus{};
        focusTarget->focusHook = [&](bool gained) {
            if (gained && !std::exchange(sentOnFocus, true)) {
                focusTree.pointer({PointerEvent::Kind::up, {10, 10}, PointerEvent::Button::left});
            }
        };
        require(!focusTree.pointer({PointerEvent::Kind::down, {10, 10}, PointerEvent::Button::left}) &&
            !focusDowns && focusUps == 1,
            "Nested release during press focus did not supersede the outer press");
    }
    auto root = std::make_shared<Probe>();
    auto back = leaf(10, 10), panel = leaf(40, 40), front = leaf(20, 20);
    panel->set_offset({12, 5});
    front->set_offset({3, 4});
    panel->add(front);
    root->add(back);
    root->add(panel);
    ElementTree tree(root);
    tree.set_viewport({80, 50});
    require(tree.hit_test({14, 9}) == panel.get() && tree.hit_test({15, 9}) == front.get(), "Nested hit offsets");
    back->set_z_index(1);
    require(tree.hit_test({15, 9}) == back.get(), "Picking ignored z order");
    back->set_z_index(0);
    std::vector<int> calls;
    front->set_focusable(true);
    back->set_focusable(true);
    front->pointer = [&](const auto& e) { calls.push_back(1); return e.position.x != 1 || e.position.y != 2; };
    panel->pointer = [&](const auto& e) {
        calls.push_back(2);
        return e.position.x == 4 && e.position.y == 6 && e.timeMs == 1234;
    };
    root->pointer = [&](const auto&) { calls.push_back(3); return false; };
    PointerEvent press{PointerEvent::Kind::down, {16, 11}, PointerEvent::Button::left};
    press.timeMs = 1234;
    require(tree.pointer(press) && calls == std::vector<int>{1, 2} && front->focused(),
        "Pointer bubbling, message time, local coordinates or focus");
    panel->key = [](const KeyEvent& e) { return e.key == 'A'; };
    require(tree.key({'A', true}), "Key did not bubble to panel");
    require(tree.key({VK_TAB, true}) && back->focused() && tree.key({VK_TAB, true, true}) && front->focused(),
        "Tab and Shift+Tab did not wrap in insertion order");
    require(tree.next_focus(false, false) == nullptr, "Last stop blocked exit to native controls");
    // A focusable element that keeps out of the focus a press gives: the press reaches it, and the
    // focus stays where it was.
    bool backPressed{};
    back->pointer = [&](const auto&) { backPressed = true; return true; };
    back->set_focus_on_press(false);
    require(tree.pointer({PointerEvent::Kind::down, {1, 1}, PointerEvent::Button::left}) && backPressed && front->focused() &&
        !back->focused(), "A press took the focus for an element that keeps out of it");
    back->set_focus_on_press(true);
    back->pointer = nullptr;

    std::weak_ptr<Probe> lifetime = front;
    front->pointer = [&](const auto&) {
        root->remove(*panel);
        require(front->focusChanges == std::vector<bool>{true, false, true, false},
            "Removing the focused subtree missed a focus transition");
        front.reset();
        panel.reset();
        require(!lifetime.expired() && tree.focused() == nullptr, "Removing a routed subtree lost lifetime or left focus");
        tree.pointer({PointerEvent::Kind::move, {1, 1}});
        return false;
    };
    calls.clear();
    tree.pointer({PointerEvent::Kind::move, {16, 11}});
    require(lifetime.expired() && calls == std::vector<int>{3, 3}, "Reentrant routing or detached recipient");
    tree.focus(back.get());
    root->set_enabled(false);
    require(!back->enabled() && !tree.focused() && !tree.move_focus() && !tree.focus(back.get()) &&
        !tree.pointer({PointerEvent::Kind::down, {1, 1}, PointerEvent::Button::left}), "Disabled subtree received input");
    root->set_enabled(true);
    require(tree.move_focus() && back->focused(), "Re-enabled tab stop was lost");

    // Wheel input over a disabled child still scrolls the nearest enabled scroll ancestor,
    // while presses over the disabled child remain rejected and a disabled scroller refuses wheel input.
    {
        auto scroller = std::make_shared<Element>(ElementLayout{Kind::scroll});
        auto disabledChild = std::make_shared<Probe>();
        disabledChild->set_preferred_size({60, 200});
        disabledChild->set_enabled(false);
        scroller->add(disabledChild);
        ElementTree wheelTree(scroller);
        wheelTree.set_viewport({60, 40});
        wheelTree.update_layout();
        require(!wheelTree.pointer({PointerEvent::Kind::down, {10, 10}, PointerEvent::Button::left}),
            "A press reached a disabled child");
        require(wheelTree.pointer({PointerEvent::Kind::wheel, {10, 10}, PointerEvent::Button::none, -1}) &&
            scroller->scroll_offset() > 0, "Wheel input over a disabled child did not scroll its enabled ancestor");
        const auto afterScroll = scroller->scroll_offset();
        scroller->set_enabled(false);
        require(!wheelTree.pointer({PointerEvent::Kind::wheel, {10, 10}, PointerEvent::Button::none, -1}) &&
            scroller->scroll_offset() == afterScroll, "Wheel input scrolled a disabled scroll container");
    }

    // Left press focuses without scrolling ancestor views, and reveal()/scroll_into_view() keep the
    // offset stable when the viewport already lies inside a taller element.
    {
        auto scroller = std::make_shared<Element>(ElementLayout{Kind::scroll});
        auto column = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto heading = leaf(100, 40);
        auto tall = leaf(100, 600);
        tall->set_focusable(true);
        tall->pointer = [](const auto&) { return true; };
        auto partlyVisible = leaf(100, 32);
        partlyVisible->set_focusable(true);
        partlyVisible->pointer = [](const auto&) { return true; };
        auto tail = leaf(100, 200);
        column->add(heading);
        column->add(tall);
        column->add(partlyVisible);
        column->add(tail);
        scroller->add(column);
        ElementTree scrollTree(scroller);
        scrollTree.set_viewport({100, 100});
        scrollTree.update_layout();

        // Viewport inside tall element: press and scroll_into_view() both leave offset unchanged.
        scroller->set_scroll_offset(200);
        scrollTree.update_layout();
        require(scrollTree.pointer({PointerEvent::Kind::down, {20, 50}, PointerEvent::Button::left}) &&
            tall->focused() && scroller->scroll_offset() == 200,
            "Press inside a tall focusable element jumped the scroll view");
        require(scroller->contains_focus() && column->contains_focus() && tall->contains_focus() && !heading->contains_focus(),
            "contains_focus did not match the focused ancestor chain");
        require(tall->scroll_into_view() && scroller->scroll_offset() == 200,
            "scroll_into_view jumped when the viewport already lay inside a tall element");

        // Above tall element -> aligns top (40); below tall element -> aligns bottom (640 - 100 = 540).
        scroller->set_scroll_offset(0);
        scrollTree.update_layout();
        require(tall->scroll_into_view() && scroller->scroll_offset() == 40,
            "scroll_into_view did not align the top of a tall element below the viewport");
        scroller->set_scroll_offset(700);
        scrollTree.update_layout();
        require(tall->scroll_into_view() && scroller->scroll_offset() == 540,
            "scroll_into_view did not align the bottom of a tall element above the viewport");

        // Press on a partly visible element (y in [640, 672], viewport [550, 650]) focuses without scrolling.
        scroller->set_scroll_offset(550);
        scrollTree.update_layout();
        require(scrollTree.pointer({PointerEvent::Kind::down, {20, 95}, PointerEvent::Button::left}) &&
            partlyVisible->focused() && scroller->scroll_offset() == 550,
            "Press on a partly visible element shifted the viewport before release");
        // Programmatic scroll_into_view() scrolls the partly visible element fully into view (572).
        require(partlyVisible->scroll_into_view() && scroller->scroll_offset() == 572,
            "scroll_into_view did not reveal a partly visible element");

        // Detached, collapsed, and clipped-out elements return false without mutating scroll offset.
        auto detached = leaf(20, 20);
        require(!detached->scroll_into_view() && !detached->contains_focus(), "Detached element scrolled or reported focus");
        partlyVisible->set_collapsed(true);
        scroller->set_scroll_offset(0);
        scrollTree.update_layout();
        require(!partlyVisible->scroll_into_view() && scroller->scroll_offset() == 0,
            "Collapsed element mutated scroll offset");
        partlyVisible->set_collapsed(false);
        partlyVisible->set_clip(layout::Rect{0, 0, 0, 0});
        scrollTree.update_layout();
        require(!partlyVisible->scroll_into_view() && scroller->scroll_offset() == 0,
            "Clipped-out element mutated scroll offset");
        partlyVisible->set_clip(std::nullopt);

        // scroll_into_view() works from on_layout_updated() without reentering update_layout(),
        // and calling it repeatedly in the same hook must not overscroll against stale bounds.
        [[maybe_unused]] auto focusFn = &ElementTree::focus;
        struct Hooked : Element {
            Hooked() { observe_layout(); }
            std::function<void()> hook;
            void on_layout_updated() override { if (auto f = std::exchange(hook, {})) { f(); } }
        };
        {
            auto sc = std::make_shared<Element>(ElementLayout{Kind::scroll});
            auto col = std::make_shared<Element>(ElementLayout{Kind::stack});
            auto lead = leaf(100, 300);
            auto target = std::make_shared<Hooked>();
            target->set_preferred_size({100, 20});
            auto trailing = leaf(100, 500);
            col->add(lead);
            col->add(target);
            col->add(trailing);
            sc->add(col);
            ElementTree t(sc);
            t.set_viewport({100, 100});
            bool firstOk{}, secondOk{};
            target->hook = [&] {
                firstOk = target->scroll_into_view();
                secondOk = target->scroll_into_view();
            };
            t.update_layout();
            const auto vis = target->viewport_bounds(true);
            require(firstOk && secondOk && sc->scroll_offset() == 220 && vis.y == 80 && vis.height == 20,
                "Repeated scroll_into_view calls during on_layout_updated overscrolled");

            // A press deferred from a layout hook must preserve non-scrolling focus after layout settles.
            auto deferTarget = leaf(100, 40);
            deferTarget->set_focusable(true);
            deferTarget->pointer = [](const auto&) { return true; };
            col->add(deferTarget);
            sc->set_scroll_offset(730);
            t.update_layout();
            // deferTarget sits at [820, 860], viewport is [730, 830] (partly visible at y=95).
            target->hook = [&] {
                t.pointer({PointerEvent::Kind::down, {20, 95}, PointerEvent::Button::left});
            };
            target->set_preferred_size({100, 20.5f});
            t.update_layout();
            require(deferTarget->focused() && sc->scroll_offset() == 730,
                "Press focus deferred from a layout hook unexpectedly scrolled the view");
        }
    }

    // Shift + vertical wheel scrolls horizontal scroll containers (unless Ctrl is also held)
    // and does not scroll vertical ones.
    {
        auto hScroller = std::make_shared<Element>(ElementLayout{Kind::scroll, layout::Axis::horizontal});
        auto vScroller = std::make_shared<Element>(ElementLayout{Kind::scroll, layout::Axis::vertical});
        auto wide = leaf(600, 600);
        vScroller->add(wide);
        hScroller->add(vScroller);
        ElementTree wheelTree(hScroller);
        wheelTree.set_viewport({100, 100});
        wheelTree.update_layout();

        PointerEvent shiftWheel{PointerEvent::Kind::wheel, {50, 50}, PointerEvent::Button::none, -1};
        shiftWheel.modifiers = MK_SHIFT;
        require(wheelTree.pointer(shiftWheel) && hScroller->scroll_offset() == 48 && vScroller->scroll_offset() == 0,
            "Shift+wheel did not scroll the horizontal container instead of the vertical one");

        PointerEvent ctrlShiftWheel = shiftWheel;
        ctrlShiftWheel.modifiers = MK_SHIFT | MK_CONTROL;
        require(wheelTree.pointer(ctrlShiftWheel) && hScroller->scroll_offset() == 48 && vScroller->scroll_offset() == 48,
            "Ctrl+Shift+wheel unexpectedly remapped to horizontal scrolling");

        // A vertical-only scroll container ignores Shift+wheel.
        auto vOnly = std::make_shared<Element>(ElementLayout{Kind::scroll, layout::Axis::vertical});
        vOnly->add(leaf(100, 600));
        ElementTree vOnlyTree(vOnly);
        vOnlyTree.set_viewport({100, 100});
        vOnlyTree.update_layout();
        require(!vOnlyTree.pointer(shiftWheel) && vOnly->scroll_offset() == 0,
            "Shift+wheel scrolled a vertical-only scroll container");
    }
    struct Widget { Probe face; };
    auto widget = std::make_shared<Widget>();
    root->add(std::shared_ptr<Element>(widget, &widget->face));
    widget->face.pointer = [](const auto&) { return true; };
    require(tree.pointer({PointerEvent::Kind::move, {1, 1}}), "Route lost ownership of an embedded element");
    struct RemovesOnFocus : Probe {
        void on_focus_changed(bool gained) override {
            if (gained) { parent()->remove(*this); }
        }
    };
    auto transient = std::make_shared<RemovesOnFocus>();
    transient->set_preferred_size({20, 20});
    transient->set_focusable(true);
    transient->set_z_index(10);
    root->add(transient);
    std::weak_ptr<Element> removed = transient;
    transient.reset();
    tree.pointer({PointerEvent::Kind::down, {1, 1}, PointerEvent::Button::left});
    require(removed.expired() && !tree.focused(), "A control removed during pointer focus stayed in the route");
    return 0;
}

int damage(const testing::Options&) {
    auto root = std::make_shared<Element>(ElementLayout{Kind::scroll});
    auto list = std::make_shared<Element>(ElementLayout{Kind::stack});
    for (int i = 0; i < 2048; ++i) { list->add(leaf(60, 10)); }
    root->add(list);
    int updates{};
    ElementTree tree(root, [&] { ++updates; });
    tree.set_viewport({60, 40});
    require(same(tree.take_dirty_bounds().value(), {0, 0, 60, 40}) && updates == 1, "Initial damage scheduling");
    auto last = std::static_pointer_cast<Probe>(list->children().back());
    const unsigned measured = last->measures;
    last->invalidate();
    require(!tree.take_dirty_bounds() && updates == 1, "Offscreen invalidation scheduled a repaint");
    auto row = list->children()[1];
    row->invalidate({2, 0, 4, 4});
    row->invalidate({3, 1, 5, 3});
    require(same(tree.take_dirty_bounds().value(), {2, 10, 6, 4}) && updates == 2, "Local dirty bounds did not coalesce");
    row->set_offset({3, 5});
    require(same(tree.take_dirty_bounds().value(), {0, 10, 60, 15}), "Move omitted old or new clipped bounds");
    row->set_offset({});
    (void)tree.take_dirty_bounds();
    last->set_focusable(true);
    require(tree.move_focus() && tree.hit_test({0, 39}) == last.get() && root->scroll_offset() == 20440,
        "Navigating into a scroll viewport did not reveal the last item");
    require(!tree.pointer({PointerEvent::Kind::wheel, {1, 20}, {}, -1}), "Scroll at boundary swallowed wheel");
    require(tree.pointer({PointerEvent::Kind::wheel, {1, 20}, {}, 1}) && root->scroll_offset() == 20392,
        "Wheel did not scroll the viewport");
    // A detent scrolls the lines the system asks for, of 16 DIPs, or a page.
    PointerEvent oneLine{PointerEvent::Kind::wheel, {1, 20}, {}, 1};
    oneLine.wheelLines = 1;
    require(tree.pointer(oneLine) && root->scroll_offset() == 20376, "A one-line detent did not scroll one line");
    PointerEvent page{PointerEvent::Kind::wheel, {1, 20}, {}, -1};
    page.wheelPages = true;
    require(tree.pointer(page) && root->scroll_offset() == 20416, "A page detent did not scroll the viewport's height");
    PointerEvent none{PointerEvent::Kind::wheel, {1, 20}, {}, 1};
    none.wheelLines = 0;
    require(!tree.pointer(none) && root->scroll_offset() == 20416, "A wheel set to scroll no lines scrolled");
    // Half a three-line detent goes back to where the checks below expect.
    require(tree.pointer({PointerEvent::Kind::wheel, {1, 20}, {}, 0.5f}) && root->scroll_offset() == 20392, "A half detent did not scroll half as far");
    require(tree.hit_test({1, 0}) == list->children()[2039].get(), "Scroll hit did not track fractional rows");
    require(last->measures == measured, "Painting state, hits or scrolling remeasured the document");
    const auto moved = list->children()[2040];
    list->remove(*moved);
    (void)tree.take_dirty_bounds();
    list->add(moved);
    tree.update_layout();
    require(moved->parent() == list.get() && moved->bounds().y == 20470, "Detached element could not be reused");

    // Mutating children inside a Kind::canvas must arrange them without dirtying ancestor measurement.
    auto outer = std::make_shared<Probe>(ElementLayout{Kind::stack});
    auto canvas = std::make_shared<Probe>(ElementLayout{Kind::canvas});
    canvas->set_preferred_size({80, 40});
    outer->add(canvas);
    ElementTree canvasTree(outer);
    canvasTree.set_viewport({80, 40});
    canvasTree.update_layout();
    const unsigned outerMeasures = outer->measures;
    const unsigned canvasMeasures = canvas->measures;
    auto item = leaf(30, 12);
    item->set_offset({5, 7});
    canvas->add(item);
    canvasTree.update_layout();
    require(outer->measures == outerMeasures && canvas->measures == canvasMeasures,
        "Adding a child to a Kind::canvas dirtied ancestor measurement");
    require(same(item->bounds(), {5, 7, 30, 12}), "Added canvas child was not arranged");
    canvas->remove(*item);
    canvasTree.update_layout();
    require(outer->measures == outerMeasures && canvas->measures == canvasMeasures,
        "Removing a child from a Kind::canvas dirtied ancestor measurement");
    return 0;
}

// Context menu requests start at the element under the pointer, or at the focused element for
// the keyboard, and bubble with positions local to each recipient.
int context_menu(const testing::Options&) {
    auto root = std::make_shared<Probe>(ElementLayout{Kind::stack});
    auto first = leaf(100, 40), second = leaf(100, 40);
    second->set_focusable(true);
    root->add(first);
    root->add(second);
    ElementTree tree(root);
    tree.set_viewport({200, 100});
    std::vector<std::pair<char, ContextMenuEvent>> seen;
    second->menu = [&](const ContextMenuEvent& e) { seen.emplace_back('s', e); return false; };
    root->menu = [&](const ContextMenuEvent& e) { seen.emplace_back('r', e); return true; };
    require(tree.context_menu(layout::Point{10, 50}) && seen.size() == 2 && seen[0].first == 's' &&
        seen[0].second.position.x == 10 && seen[0].second.position.y == 10 && !seen[0].second.keyboard &&
        seen[1].first == 'r' && seen[1].second.position.y == 50, "A click's request did not bubble with local positions");
    seen.clear();
    require(!tree.context_menu(std::nullopt) && seen.empty(), "A keyboard request without focus reached an element");
    tree.focus(second.get());
    require(tree.context_menu(std::nullopt) && seen.size() == 2 && seen[0].second.keyboard &&
        seen[0].second.position.x == 0 && seen[0].second.position.y == 40 && seen[1].second.position.y == 80,
        "A keyboard request did not start at the focused element's lower-left corner");
    seen.clear();
    second->set_enabled(false);
    require(!tree.context_menu(layout::Point{10, 50}) && seen.empty(), "A disabled element received a request");
    return 0;
}
}

// When the focused element can no longer have the focus nothing has it, and Tab goes on from there.
int losing_focus(const testing::Options&) {
    struct Fixture {
        std::shared_ptr<Probe> root = std::make_shared<Probe>(ElementLayout{Kind::stack});
        std::shared_ptr<Probe> group = std::make_shared<Probe>(ElementLayout{Kind::stack});
        std::vector<std::shared_ptr<Probe>> stops;
        ElementTree tree{root};
        // Stops 0, 1 to 3 in the group, and 4.
        Fixture() {
            for (int i = 0; i < 5; ++i) {
                stops.push_back(leaf(40, 10));
                stops.back()->set_focusable(true);
                if (i == 1) { root->add(group); }
                (i > 0 && i < 4 ? group : root)->add(stops.back());
            }
            tree.set_viewport({40, 100});
        }
        int focused() const {
            const auto at = std::ranges::find_if(stops, [](const auto& stop) { return stop->focused(); });
            return at == stops.end() ? -1 : static_cast<int>(at - stops.begin());
        }
        void tab(bool backwards, int expected, const char* message) {
            (void)tree.key({VK_TAB, true, backwards});
            require(focused() == expected, message);
        }
    };
    const std::function<void(Fixture&, Probe&)> losses[]{
        [](Fixture&, Probe& stop) { stop.set_enabled(false); },
        [](Fixture&, Probe& stop) { stop.set_collapsed(true); },
        [](Fixture&, Probe& stop) { stop.set_focusable(false); },
        [](Fixture&, Probe& stop) { stop.parent()->remove(stop); },
        [](Fixture& f, Probe& stop) { stop.set_clip(layout::Rect{}); f.tree.update_layout(); }};
    for (const auto& lose : losses) {
        for (const int from : {0, 1, 2, 3, 4}) {
            for (const bool backwards : {false, true}) {
                Fixture f;
                require(f.tree.focus(f.stops[from].get()), "Focus a stop");
                lose(f, *f.stops[from]);
                require(!f.tree.focused(), "The focus moved by itself");
                require(!f.tree.next_focus(backwards, false) == (from == (backwards ? 0 : 4)),
                    "The way out of the tree was not at its end");
                f.tab(backwards, (from + (backwards ? 4 : 1)) % 5, "Tab did not go on from where the focus was lost");
            }
        }
    }
    {
        // The place goes with everything around it, and new content takes it.
        Fixture f;
        f.tree.focus(f.stops[2].get());
        for (const int i : {2, 1, 3}) { f.group->remove(*f.stops[i]); }
        const std::weak_ptr<Probe> gone = f.stops[2];
        f.stops[2] = leaf(40, 10);
        require(gone.expired(), "The place where the focus was lost kept a removed element");
        f.stops[2]->set_focusable(true);
        f.group->add(f.stops[2]);
        f.tab(false, 2, "Tab did not find the content that replaced the focused element");
        f.root->remove(*f.group);
        f.tab(true, 0, "Shift+Tab did not go back from a group that is gone");
    }
    {
        // A layout hook removes the element after it lost the focus, just as the next stop is looked for.
        struct Hook final : Element {
            Hook() { observe_layout(); }
            std::function<void()> act;
            void on_layout_updated() override { if (const auto once = std::exchange(act, {})) { once(); } }
        };
        Fixture f;
        auto hook = std::make_shared<Hook>();
        f.root->add(hook);
        f.tree.focus(f.stops[2].get());
        f.stops[2]->set_enabled(false);
        hook->act = [&] { f.group->remove(*f.stops[2]); };
        hook->set_preferred_size({40, 5});
        require(f.tree.next_focus(false, false) == f.stops[3].get(), "A layout hook made Tab lose its place");

        // Now the hook only runs with the layout that a hover handler asks for at the end of another.
        Fixture g;
        auto late = std::make_shared<Hook>();
        g.root->add(late);
        g.tree.focus(g.stops[2].get());
        g.stops[2]->set_enabled(false);
        g.tree.pointer({PointerEvent::Kind::move, {5, 5}});
        g.stops[1]->hoverChanged = [&](bool inside) {
            if (!inside) { return; }
            late->act = [&] { g.group->remove(*g.stops[2]); };
            late->set_preferred_size({40, 5});
        };
        g.stops[0]->set_collapsed(true);
        require(g.tree.next_focus(false, false) == g.stops[3].get(), "A hover handler made Tab lose its place");
    }
    {
        Fixture f;
        f.tree.focus(f.stops[2].get());
        f.stops[2]->set_enabled(false);
        f.tree.focus(nullptr);
        f.tab(false, 0, "Clearing the focus did not start over");
        f.tree.focus(f.stops[3].get());
        f.stops[3]->set_enabled(false);
        require(!f.tree.focus(f.stops[2].get()), "A disabled element took the focus");
        f.tab(false, 4, "A refused focus forgot where the last one was lost");
    }
    return 0;
}

// A container that arranges a notice over other content leaves the pointer to that content.
int passing(const testing::Options&) {
    using Kind = PointerEvent::Kind;
    using Layout = ElementLayout;
    auto root = std::make_shared<Probe>();
    auto below = leaf(100, 100), notice = leaf(30, 40);
    auto layer = std::make_shared<Probe>(Layout{Layout::Kind::stack});
    auto row = std::make_shared<Probe>(Layout{Layout::Kind::stack, layout::Axis::horizontal});
    below->set_cursor(Cursor::hand);
    layer->add(row);
    row->add(notice);
    row->set_offset({0, 10});
    root->add(below);
    root->add(layer);
    ElementTree tree(root);
    tree.set_viewport({100, 100});
    tree.pointer({Kind::move, {60, 20}});
    require(row->hovered() && !below->hovered() && tree.cursor_at({60, 20}) == Cursor::arrow, "A container was not hit in its own area");

    layer->set_hit_testable(false);
    row->set_hit_testable(false);
    tree.update_layout();
    require(below->hovered() && !layer->hovered() && !row->hovered(), "The hover of a still pointer did not pass through");
    require(tree.hit_test({60, 20}) == below.get() && tree.hit_test({60, 90}) == below.get() &&
        tree.cursor_at({60, 20}) == Cursor::hand, "The pointer did not pass through nested containers");
    require(tree.hit_test({10, 20}) == notice.get(), "A child inside took no pointer input");
    std::vector<int> calls;
    notice->pointer = [&](const auto&) { calls.push_back(1); return false; };
    layer->pointer = [&](const auto&) { calls.push_back(2); return true; };
    below->pointer = [&](const auto&) { calls.push_back(3); return true; };
    require(tree.pointer({Kind::down, {10, 20}, PointerEvent::Button::left}) && calls == std::vector<int>{1, 2} &&
        notice->hovered() && layer->hovered() && !below->hovered(), "The input of a child did not bubble through its container");
    require(tree.pointer({Kind::down, {60, 20}, PointerEvent::Button::left}) && calls == std::vector<int>{1, 2, 3},
        "A press did not reach the content below");

    notice->set_hit_testable(false);
    below->set_hit_testable(false);
    require(tree.hit_test({10, 20}) == root.get(), "The last container was not hit");
    root->set_hit_testable(false);
    tree.update_layout();
    require(!tree.hit_test({10, 20}) && !root->hovered() && !tree.pointer({Kind::down, {10, 20}, PointerEvent::Button::left}),
        "A tree without a hit still took input");
    row->set_hit_testable(true);
    tree.update_layout();
    require(row->hovered() && layer->hovered() && tree.hit_test({10, 5}) == nullptr, "The container did not take the pointer again");

    // One layer after the other steps aside for a pointer that rests over them.
    auto pile = std::make_shared<Probe>();
    std::vector<std::shared_ptr<Probe>> layers;
    for (int i = 0; i < 3; ++i) { layers.push_back(leaf(100, 100)); pile->add(layers.back()); }
    int updates{};
    ElementTree quiet(pile, [&] { ++updates; });
    quiet.set_viewport({100, 100});
    quiet.pointer({Kind::move, {50, 50}});
    (void)quiet.take_dirty_bounds();
    layers[1]->hoverChanged = [&](bool inside) { if (inside) { layers[1]->set_hit_testable(false); } };
    updates = 0;
    layers[2]->set_hit_testable(false);
    (void)quiet.take_dirty_bounds();
    require(layers[1]->hovered() && updates == 2, "A layer that steps aside under the pointer waited for no update");
    (void)quiet.take_dirty_bounds();
    require(layers[0]->hovered() && !layers[1]->hovered(), "The hover stayed with a layer that stepped aside");
    return 0;
}

int hover(const testing::Options&) {
    using Kind = PointerEvent::Kind;
    auto root = std::make_shared<Probe>(ElementLayout{ElementLayout::Kind::stack});
    auto first = leaf(100, 40), second = leaf(100, 40);
    root->add(first);
    root->add(second);
    ElementTree tree(root);
    tree.set_viewport({200, 100});
    tree.pointer({Kind::move, {10, 10}});
    require(first->hovered() && !second->hovered(), "The pointer did not hover the element under it");
    root->remove(*first);
    tree.update_layout();
    require(second->hovered() && !first->hovered(), "An element that moved under a still pointer was not hovered");
    auto replacement = leaf(100, 40);
    root->insert(0, replacement);
    tree.update_layout();
    require(replacement->hovered() && !second->hovered(), "An element added under a still pointer was not hovered");
    tree.pointer_leave();
    root->remove(*replacement);
    tree.update_layout();
    require(!second->hovered() && !root->hovered(), "Hover came back after the pointer left");

    {
        // The new hover changes the layout once more, and nobody else asks for the update that shows it.
        auto panel = std::make_shared<Probe>(ElementLayout{ElementLayout::Kind::stack});
        auto top = leaf(100, 40), next = leaf(100, 40);
        panel->add(top);
        panel->add(next);
        int updates{};
        ElementTree quiet(panel, [&] { ++updates; });
        quiet.set_viewport({100, 100});
        quiet.pointer({Kind::move, {10, 10}});
        (void)quiet.take_dirty_bounds();
        next->hoverChanged = [&](bool inside) { if (inside) { next->set_preferred_size({100, 60}); } };
        updates = 0;
        top->set_collapsed(true);
        (void)quiet.take_dirty_bounds();
        require(next->hovered() && next->bounds().height == 40 && updates == 2, "A change by a hover handler waited for no update");
        (void)quiet.take_dirty_bounds();
        require(next->bounds().height == 60 && updates == 2, "The update did not apply the change, or asked for more");

        // An element that moves away from the pointer that hovers it, and comes back without it.
        next->hoverChanged = [&](bool inside) { panel->set_layout({.kind = ElementLayout::Kind::stack, .padding = {0, inside ? 50.f : 0.f, 0, 0}}); };
        const auto drain = [&] {
            int count{};
            for (; updates && count < 1000; ++count) {
                updates = 0;
                (void)quiet.take_dirty_bounds();
                quiet.update_layout();   // As a window does for what it hosts.
            }
            return count;
        };
        quiet.pointer({Kind::move, {10, 90}});
        (void)drain();
        quiet.pointer({Kind::move, {10, 10}});
        updates = 1;
        require(drain() < 40, "A handler that undoes its own cause kept the tree updating");
        // The next change by the hover of a still pointer gets its update again.
        next->hoverChanged = {};
        panel->set_layout({.kind = ElementLayout::Kind::stack});
        top->set_collapsed(false);
        quiet.pointer({Kind::move, {10, 10}});
        (void)drain();
        require(top->hovered(), "The hover did not go back to the first element");
        next->hoverChanged = [&](bool inside) { if (inside) { next->set_preferred_size({100, 30}); } };
        updates = 0;
        top->set_collapsed(true);
        (void)quiet.take_dirty_bounds();
        require(next->hovered() && updates == 2, "The tree stopped asking for updates for good");
    }

    {
        // Below a pointer at rest, a layout that never settles must not start another one to find the hover.
        struct Restless final : Element {
            Restless() { observe_layout(); }
            void on_layout_updated() override { set_preferred_size({100, bounds().height == 10 ? 20.f : 10.f}); }
        };
        auto panel = std::make_shared<Probe>(ElementLayout{ElementLayout::Kind::stack});
        panel->add(std::make_shared<Restless>());
        ElementTree restless(panel);
        restless.set_viewport({100, 100});
        restless.pointer({Kind::move, {10, 5}});
        (void)restless.take_dirty_bounds();
        restless.pointer({Kind::move, {10, 90}});
        require(panel->hovered(), "A pointer event did not find the hover of a layout that does not settle");
    }

    second->hoverChanged = [&](bool inside) { if (!inside) { root->remove(*second); } };
    tree.pointer({Kind::move, {10, 10}});
    tree.pointer_leave();
    tree.update_layout();
    require(!second->parent() && !second->hovered() && !root->hovered(),
        "A child removing itself on leave stranded its parent's hover");

    // The tree is the only owner. Both enter and the matching leave must finish before destruction.
    std::weak_ptr<Probe> removed;
    std::vector<bool> changes;
    bool delivered{};
    auto transient = leaf(100, 40);
    removed = transient;
    transient->hoverChanged = [&](bool inside) {
        changes.push_back(inside);
        if (inside) { root->remove(*root->children().front()); }
        require(!removed.expired(), "Self-removal destroyed an active hover callback");
    };
    transient->pointer = [&](const auto&) { delivered = true; return true; };
    root->add(std::move(transient));
    tree.pointer({Kind::down, {10, 10}, PointerEvent::Button::left});
    require(removed.expired() && changes == std::vector<bool>{true, false} && !delivered && root->hovered(),
        "A self-removing hit survived enter or received a stale press");

    root->add(first);
    auto destination = leaf(100, 40);
    removed = destination;
    destination->pointer = [&](const auto&) { delivered = true; return true; };
    root->add(std::move(destination));
    first->hoverChanged = [&](bool inside) { if (!inside) { root->remove(*root->children().back()); } };
    tree.pointer({Kind::move, {10, 10}});
    tree.pointer({Kind::move, {10, 50}});
    require(removed.expired() && !delivered && !first->hovered() && root->hovered(),
        "A leave handler removed the next hit but it still received input");

    first->hoverChanged = [&](bool inside) { if (inside) { tree.pointer_leave(); } };
    tree.pointer({Kind::move, {10, 10}});
    require(!first->hovered() && !root->hovered(), "An interrupted enter overrode a nested leave");

    first->hoverChanged = {};
    root->add(second);
    second->hoverChanged = [&](bool inside) {
        if (!inside) {
            root->remove(*first);
            tree.pointer({Kind::move, {10, 10}});
        }
    };
    tree.pointer({Kind::move, {10, 50}});
    root->remove(*second);
    require(root->children().empty() && !second->hovered() && root->hovered(),
        "Nested input re-entered a detaching child or sibling removal invalidated its index");

    auto candidate = leaf(100, 40);
    candidate->set_focusable(true);
    candidate->hoverChanged = [&](bool inside) { if (inside) { root->remove(*root->children().front()); } };
    removed = candidate;
    root->add(std::move(candidate));
    require(!tree.focus(root->children().front().get()) && !tree.focused() && removed.expired(),
        "A focus candidate removed by a layout hover callback survived or gained focus");

    tree.pointer_leave();
    auto refreshOnEntry = [&](bool inside) {
        if (inside) {
            root->invalidate_measure();
            tree.update_layout();
        }
    };
    root->hoverChanged = first->hoverChanged = refreshOnEntry;
    first->pointer = [](const auto& event) { return event.kind == Kind::down; };
    root->add(first);
    require(tree.pointer({Kind::down, {10, 10}, PointerEvent::Button::left}) && first->hovered(),
        "A layout refresh during parent or child enter swallowed the initial press");

    // Scrolling moves the next element under a still pointer.
    auto scroll = std::make_shared<Probe>(ElementLayout{ElementLayout::Kind::scroll, Axis::vertical, 0, 1, 100.f});
    auto content = std::make_shared<Probe>(ElementLayout{ElementLayout::Kind::stack});
    std::vector<std::shared_ptr<Probe>> rows;
    for (int i = 0; i < 5; ++i) {
        rows.push_back(leaf(100, 40));
        content->add(rows.back());
    }
    scroll->add(content);
    ElementTree scrolled(scroll);
    scrolled.set_viewport({100, 100});
    scrolled.pointer({Kind::move, {10, 10}});
    require(rows[0]->hovered(), "The first row was not hovered");
    scroll->set_scroll_offset(40);
    scrolled.update_layout();
    require(rows[1]->hovered() && !rows[0]->hovered(), "Scrolling did not move the hover to the row under the pointer");
    return 0;
}

// Stack and flex children sit across the axis as their parent or they ask, and leftover room goes
// where the parent's main alignment puts it.
int alignment(const testing::Options&) {
    using layout::Align;
    auto column = std::make_shared<Element>(ElementLayout{Kind::stack, Axis::vertical, 0});
    auto stretched = leaf(30, 10), start = leaf(30, 10), centred = leaf(30, 10), ended = leaf(30, 10), wide = leaf(300, 10);
    start->set_align(Align::start);
    centred->set_align(Align::center);
    ended->set_align(Align::end);
    wide->set_align(Align::center);
    for (const auto& child : {stretched, start, centred, ended, wide}) { column->add(child); }
    ElementTree tree(column);
    tree.set_viewport({100, 100});
    tree.update_layout();
    require(same(stretched->bounds(), {0, 0, 100, 10}), "A child stretched across the column by default");
    require(same(start->bounds(), {0, 10, 30, 10}), "A start-aligned child kept its breadth at the start");
    require(same(centred->bounds(), {35, 20, 30, 10}), "A centred child sat in the middle");
    require(same(ended->bounds(), {70, 30, 30, 10}), "An end-aligned child sat at the end");
    require(same(wide->bounds(), {0, 40, 100, 10}), "A child broader than the column was not clamped to it");
    require(tree.hit_test({10, 25}) != centred.get() && tree.hit_test({40, 25}) == centred.get(), "Hit testing ignored the alignment");

    // The parent's alignment applies to every child without one of its own, and changing either
    // arranges them again.
    auto plain = leaf(30, 10);
    column->add(plain);
    column->set_layout(ElementLayout{.kind = Kind::stack, .crossAlign = Align::end});
    tree.update_layout();
    require(same(stretched->bounds(), {70, 0, 30, 10}) && same(plain->bounds(), {70, 50, 30, 10}), "The column's alignment was ignored");
    require(same(start->bounds(), {0, 10, 30, 10}), "A child's own alignment did not win over the column's");
    start->set_align(std::nullopt);
    tree.update_layout();
    require(same(start->bounds(), {70, 10, 30, 10}), "Clearing a child's alignment did not follow the column");
    start->set_align(Align::stretch);
    tree.update_layout();
    require(same(start->bounds(), {0, 10, 100, 10}), "A stretched child in an end-aligned column did not fill it");

    // A row centres children across its height, and leftover length goes where main alignment says.
    auto row = std::make_shared<Element>(ElementLayout{.kind = Kind::flex, .axis = Axis::horizontal, .gap = 10,
        .crossAlign = Align::center, .mainAlign = Align::center});
    auto a = leaf(20, 10), b = leaf(30, 40);
    row->add(a);
    row->add(b);
    ElementTree rowTree(row);
    rowTree.set_viewport({100, 40});
    rowTree.update_layout();
    require(same(a->bounds(), {20, 15, 20, 10}) && same(b->bounds(), {50, 0, 30, 40}), "A centred row misplaced its children");
    row->set_layout(ElementLayout{.kind = Kind::flex, .axis = Axis::horizontal, .gap = 10, .crossAlign = Align::end, .mainAlign = Align::end});
    rowTree.update_layout();
    require(same(a->bounds(), {40, 30, 20, 10}) && same(b->bounds(), {70, 0, 30, 40}), "An end-aligned row misplaced its children");
    // A flex weight takes the room, so main alignment has none to place.
    a->set_flex_grow(1);
    rowTree.update_layout();
    require(same(a->bounds(), {0, 30, 60, 10}) && same(b->bounds(), {70, 0, 30, 40}), "Main alignment moved a row whose weights took the room");
    // Children that overflow start at the start.
    a->set_flex_grow(0);
    rowTree.set_viewport({40, 40});
    rowTree.update_layout();
    require(a->bounds().x == 0, "Overflowing children did not start at the start");
    return 0;
}

int collapsed(const testing::Options&) {
    auto panel = std::make_shared<Element>(ElementLayout{Kind::stack, Axis::vertical, 2});
    for (int i = 0; i < 10; ++i) { panel->add(leaf(20, 10)); }
    auto item = panel->children()[4];
    struct Target final : Element {
        using Element::capture_pointer;
        bool lost{};
        void on_capture_lost() noexcept override { lost = true; }
    };
    auto target = std::make_shared<Target>();
    target->set_focusable(true);
    item->add(target);
    ElementTree tree(panel);
    tree.set_viewport({160, 160});
    tree.pointer({PointerEvent::Kind::move, {5, 49}});
    require(target->hovered() && target->request_focus() && target->capture_pointer(), "Missing focus or capture");
    (void)tree.take_dirty_bounds();
    item->set_collapsed(true);
    require(!target->hovered() && !target->focused() && target->lost && !target->interactive(), "Hidden input survived");
    require(tree.take_dirty_bounds() && tree.hit_test({5, 49}) == panel->children()[5].get() &&
            panel->desired_size().height == 106 && !tree.next_focus() && !target->request_focus(),
            "A collapsed child took a gap or broke ordered hit testing");
    require(item->parent() == panel.get() && target->viewport_bounds(true).height == 0, "Collapsed subtree was detached or visible");
    item->set_preferred_size({20, 18});
    tree.update_layout();
    item->set_collapsed(false);
    tree.update_layout();
    require(item->bounds().height == 18 && target->hovered() && tree.next_focus() == target.get(), "Did not restore changed subtree");
    panel->set_layout({Kind::grid, Axis::vertical, 2, 3});
    item->set_collapsed(true);
    tree.update_layout();
    require(panel->children()[5]->bounds().x == 54 && panel->children()[5]->bounds().y == 12,
            "Collapsed item occupied a grid cell");
    panel->set_collapsed(true);
    require(!tree.hit_test({1, 1}), "Collapsed root accepted input");
    panel->set_collapsed(false);
    require(tree.hit_test({1, 1}) == panel->children()[0].get() && item->collapsed(), "Lost nested collapse");
    return 0;
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {{"layout", arrangement}, {"alignment", alignment}, {"routing", routing}, {"clipping", clipping}, {"cursors", cursors}, {"layout-hooks", layout_hooks}, {"damage", damage},
        {"context-menu", context_menu}, {"hover", hover}, {"passing", passing}, {"losing-focus", losing_focus}, {"collapsed", collapsed}});
}
