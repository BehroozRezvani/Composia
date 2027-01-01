#include <composia/Controls.hpp>
#include <composia/ElementAccessibility.hpp>
#include "support/TestSupport.hpp"
#include <array>
#include <limits>

using namespace composia;
namespace ui = composia::controls;
using testing::require;

namespace {
void radio_group() {
    using Group = ui::RadioGroup;
    require(testing::throws<std::invalid_argument>([] { Group empty(L"Empty", {}); }) &&
        testing::throws<std::invalid_argument>([] { Group missing(L"Order", {L"First"}, 1); }),
        "A radio group accepted a missing choice");
    auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
    auto group = std::make_shared<Group>(L"Order", std::vector<std::wstring>{L"First", L"Second", L"Third"}, 2);
    auto next = std::make_shared<ui::Toggle>(L"Reverse");
    root->add(group);
    root->add(next);
    ElementTree tree(root);
    tree.set_viewport({160, 140});
    std::vector<std::size_t> seen;
    auto watch = group->on_selection([&](std::size_t i) { seen.push_back(i); });
    group->option(1).set_enabled(false);
    require(tree.key({VK_TAB, true}) && group->option(2).state().focused && group->selected() == 2,
        "Tab missed the chosen radio button");
    require(!group->select(1) && group->select(2) && seen.empty(), "Disabled or repeated choice raised a change");
    tree.key({VK_RIGHT, true});
    require(group->selected() == 0 && !group->option(2).state().selected, "Right did not wrap");
    tree.key({VK_DOWN, true});
    tree.key({VK_UP, true});
    require(seen == std::vector<std::size_t>{0, 2, 0}, "Arrows stopped on a disabled option");
    tree.key({VK_END, true});
    tree.key({VK_HOME, true});
    require(group->selected() == 0 && seen.size() == 5, "Home or End missed a radio button");
    require(tree.key({VK_TAB, true}) && next->focused(), "The group took more than one Tab stop");
    tree.pointer({PointerEvent::Kind::down, {8, 72}, PointerEvent::Button::left});
    tree.pointer({PointerEvent::Kind::up, {8, 72}, PointerEvent::Button::left});
    require(group->focused() && group->selected() == 2 && seen.size() == 6, "A press did not choose the option");
    require(!group->option(2).select_item(SelectionAction::remove) && !group->option(0).select_item(SelectionAction::add),
        "A radio group allowed no choice or two choices");
    group->option(2).set_enabled(false);
    require(!group->option(2).state().focused && !group->option(2).state().focusVisible &&
        !group->accessibility()->selection->current(), "A disabled choice kept the group's focus");
    group->option(0).set_enabled(false);
    require(!group->focused() && tree.key({VK_TAB, true}) && next->focused(), "Tab stopped on an unavailable group");
    group->option(0).set_enabled(true);
    require(group->request_focus() && tree.key({VK_DOWN, true}) && group->selected() == 0,
        "A re-enabled radio button was unreachable");
    group->option(2).set_enabled(true);
    group->select(2);
    root->set_collapsed(true);
    seen.clear();
    require(group->select(0) && group->selected() == 0 && seen == std::vector<std::size_t>{0} && !group->request_focus(),
        "A hidden group refused a choice from code, or took the keyboard");
    require(!group->select(1) && group->select(2), "A hidden group chose a disabled option");
    root->set_enabled(false);
    require(!group->select(0) && group->selected() == 2, "A disabled and hidden group changed selection");
    root->set_enabled(true);
    root->set_collapsed(false);
    // Keys pass a single hidden option. Code can choose it.
    group->option(1).set_enabled(true);
    group->select(0);
    group->option(1).set_collapsed(true);
    require(group->request_focus() && tree.key({VK_RIGHT, true}) && group->selected() == 2, "Right chose a hidden option");
    tree.key({VK_LEFT, true});
    require(group->selected() == 0, "Left chose a hidden option");
    group->option(1).set_collapsed(false);
    group->option(0).set_collapsed(true);
    group->option(2).set_collapsed(true);
    group->select(1);
    tree.key({VK_HOME, true});
    tree.key({VK_END, true});
    require(group->selected() == 1 && group->select(0) && group->selected() == 0, "Home or End chose a hidden option, or code could not");
    for (std::size_t i : {0, 2}) { group->option(i).set_collapsed(false); }
    group->select(2);
    group->set_enabled(false);
    require(!group->select(0) && group->selected() == 2, "A disabled group changed selection");
    require(testing::throws<std::out_of_range>([&] { group->select(3); }), "A missing radio option could be selected");
}

void toggle_drag() {
    using Kind = PointerEvent::Kind;
    using Mouse = PointerEvent::Button;
    auto button = std::make_shared<ui::Toggle>(L"Night mode");
    ElementTree tree(button);
    tree.set_viewport({80, 32});
    std::vector<bool> changes;
    auto watch = button->on_change([&](bool on) {
        require(!button->drag_position() && !button->state().pressed, "Change exposed a pending press");
        require(button->accessibility()->toggle->on == on, "Automation lagged the committed value");
        changes.push_back(on);
    });
    const auto send = [&](Kind kind, float x, std::uint32_t time = 0) {
        PointerEvent event{kind, {x, 16}, kind == Kind::move ? Mouse::none : Mouse::left};
        event.timeMs = time;
        return tree.pointer(event);
    };
    const auto cancel = [&] {
        require(!button->drag_position() && !button->state().pressed, "Cancelled drag kept its preview");
        send(Kind::up, 60);
        require(!button->checked() && changes.empty(), "Cancelled drag committed on release");
    };

    send(Kind::down, 10);
    send(Kind::move, 100);
    send(Kind::up, 100);
    require(!button->checked() && changes.empty(), "Default toggle dragged outside its bounds");
    require(testing::throws<std::invalid_argument>([&] { button->set_drag_travel(-1); }) &&
        testing::throws<std::invalid_argument>([&] { button->set_drag_travel(std::numeric_limits<float>::infinity()); }),
        "Toggle accepted invalid travel");
    button->set_drag_travel(40);
    send(Kind::down, 10);
    const float jitter = std::min(20.f, float(std::abs(GetSystemMetricsForDpi(SM_CXDRAG, 96))));
    send(Kind::move, 10 + jitter);
    require(!button->drag_position(), "Motion within the drag threshold started a drag");
    send(Kind::up, 10 + jitter);
    require(button->checked(), "A tap did not toggle");
    send(Kind::down, 60);
    send(Kind::move, 38);
    send(Kind::move, 50);
    require(button->drag_position() == .75f && button->checked() && button->state().checked,
        "Dragging from on lost its grab point or changed the checked state");
    send(Kind::up, 50);
    require(changes == std::vector<bool>{true}, "Short drag did not return to on");
    send(Kind::down, 60);
    send(Kind::move, -10);
    require(button->drag_position() == 0 && button->state().pressed, "Drag outside lost capture or exceeded travel");
    send(Kind::up, -10);
    send(Kind::down, 10, 100);
    send(Kind::move, 40, 130);
    require(button->drag_position() == .75f && !button->accessibility()->toggle->on, "Preview leaked to UIA");
    send(Kind::up, 40, 400);
    require(changes == std::vector<bool>{true, false, true}, "Drag changed the value more than once");

    // A short flick chooses its direction, even across the millisecond counter wrap.
    // First drag against the stop so the system drag threshold cannot mask a short flick.
    const auto start = [&](float x, std::uint32_t time) {
        send(Kind::down, x, time);
        send(Kind::move, x + (button->checked() ? 22 : -22), time);
    };
    start(50, 0xfffffff0u);
    send(Kind::move, 44, 4);
    send(Kind::up, 44, 14);
    require(!button->checked(), "Flick to off was lost at wrap");
    start(10, 100);
    send(Kind::move, 16, 120);
    send(Kind::up, 16, 300);
    require(!button->checked(), "Pausing before release kept stale velocity");
    start(10, 400);
    send(Kind::move, 16, 420);
    send(Kind::up, 17, 430);
    require(button->checked(), "Flick to on stopped short");
    start(50, 500);
    for (unsigned i = 1; i <= 16; ++i) { send(Kind::move, 50.f - i, 500 + 10 * i); }
    send(Kind::up, 33, 670);
    require(button->checked(), "Slow motion across the sample window counted as a flick");
    button->set_checked(false);
    button->set_drag_travel(22);
    send(Kind::down, 10, 0);
    send(Kind::move, 100, 20);
    (void)tree.take_dirty_bounds();
    send(Kind::move, 100, 200);
    send(Kind::move, 90, 220);
    require(!tree.take_dirty_bounds(), "Motion past the stop repainted the same preview");
    send(Kind::up, 90, 230);
    require(button->checked(), "Movement beyond the track reversed a completed drag");
    button->set_checked(false);
    changes.clear();

    send(Kind::down, 10);
    send(Kind::move, 45);
    require(tree.key({VK_ESCAPE, true}), "Escape did not cancel a drag");
    cancel();
    send(Kind::down, 10);
    send(Kind::move, 45);
    tree.focus(nullptr);
    cancel();
    send(Kind::down, 10);
    send(Kind::move, 45);
    button->set_enabled(false);
    button->set_enabled(true);
    cancel();
    send(Kind::down, 10);
    send(Kind::move, 45);
    button->set_drag_travel(20);
    cancel();
    send(Kind::down, 10);
    send(Kind::move, 24);
    send(Kind::move, 14);
    auto set = button->accessibility()->toggle->set;
    set(true);
    send(Kind::up, 14);
    require(button->checked() && changes == std::vector<bool>{true}, "A drag overwrote an automation change");
    require(tree.key({VK_SPACE, true}) && tree.key({VK_SPACE, false}) && !button->checked(), "Space after a drag");
    require(tree.key({VK_RETURN, true}) && button->checked(), "Enter after a drag");
    button->set_drag_travel(0);
    send(Kind::down, 40);
    send(Kind::up, 42);
    require(!button->checked(), "Click behaviour did not return");
}

void splitter() {
    using Axis = layout::Axis;
    using Kind = PointerEvent::Kind;
    using Mouse = PointerEvent::Button;
    require(testing::throws<std::invalid_argument>([] { ui::Splitter bad(L"Size", 80, 40, 60); }),
        "A splitter accepted reversed limits");
    require(testing::throws<std::invalid_argument>([] { ui::Splitter bad(L"Size", 0, 40, 0, Axis::vertical, 0); }),
        "A splitter accepted a zero step");
    for (auto axis : {Axis::horizontal, Axis::vertical}) {
        const bool across = axis == Axis::horizontal;
        auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack, axis});
        auto pane = std::make_shared<Element>();
        pane->set_focusable(true);
        auto divider = std::make_shared<ui::Splitter>(L"Pane size", 40, 120, 60, axis, 5);
        const auto place = [&](double v) {
            const auto length = static_cast<float>(v);
            pane->set_preferred_size(across ? layout::Size{length, 0} : layout::Size{0, length});
        };
        place(60);
        root->add(pane);
        root->add(divider);
        ElementTree tree(root);
        tree.set_viewport({200, 200});
        std::vector<double> changes;
        unsigned finished{};
        auto watch = divider->on_resize([&](double v, bool done) {
            place(v);
            changes.push_back(v);
            if (done) { ++finished; }
        });
        const auto at = [&](float v) { return across ? layout::Point{v, 10} : layout::Point{10, v}; };
        require(pane->request_focus(), "The pane did not take focus");
        tree.pointer({Kind::down, at(62), Mouse::left});
        tree.pointer({Kind::up, at(62), Mouse::left});
        require(changes.empty(), "A click resized the pane");
        tree.pointer({Kind::down, at(62), Mouse::left});
        tree.pointer({Kind::move, at(72)});
        tree.pointer({Kind::up, at(72), Mouse::right});
        tree.pointer({Kind::move, at(82)});
        require(pane->focused() && divider->state().pressed && divider->value() == 80 && !finished,
            "A moving splitter lost its grip or took focus");
        tree.pointer({Kind::move, at(190)});
        tree.pointer({Kind::move, at(180)});
        tree.pointer({Kind::up, at(180), Mouse::left});
        require(changes == std::vector<double>{70, 80, 120, 120} && finished == 1 && !divider->state().pressed,
            "The splitter repeated a limit or missed the release");
        tree.pointer({Kind::down, at(122), Mouse::left});
        tree.pointer({Kind::move, at(0)});
        divider->set_enabled(false);
        divider->set_enabled(true);
        tree.pointer({Kind::up, at(90), Mouse::left});
        require(divider->value() == 40 && finished == 1, "Lost capture committed the drag");
        divider->set_range(20, 150, 80);
        require(testing::throws<std::invalid_argument>([&] { divider->set_range(20, 150, 151); }),
            "The splitter took a size outside the range");
        require(changes.size() == 5 && divider->request_focus(), "Layout raised a resize or the splitter refused focus");
        tree.key({static_cast<unsigned>(across ? VK_RIGHT : VK_DOWN), true});
        require(divider->value() == 85 && finished == 2, "A splitter key moved the wrong way");
        tree.key({VK_NEXT, true});
        require(divider->value() == 105, "Page Down moved against the arrow");
        tree.key({VK_PRIOR, true});
        require(divider->value() == 85, "Page Up did not restore the pane size");
        tree.key({VK_END, true});
        tree.key({VK_END, true});
        require(divider->value() == 150 && finished == 5, "End missed or repeated the new limit");
        tree.key({static_cast<unsigned>(across ? VK_LEFT : VK_UP), true});
        require(divider->value() == 145, "The splitter did not step back");
        tree.key({VK_HOME, true});
        require(divider->value() == 20, "Home missed the new minimum");
        tree.pointer({Kind::down, at(22), Mouse::left});
        tree.pointer({Kind::move, at(48), Mouse::left});
        divider->set_range(20, 44, 44);
        place(44);
        tree.pointer({Kind::up, at(48), Mouse::left});
        require(changes.back() == 44 && finished == 8, "Release overwrote the size taken by the pane");
        tree.pointer({Kind::down, at(46), Mouse::left});
        tree.pointer({Kind::move, at(36)});
        tree.key({VK_HOME, true});
        require(!divider->state().pressed && divider->value() == 20 && finished == 9, "A key left the drag active");
        tree.pointer({Kind::down, at(22), Mouse::left});
        tree.pointer({Kind::move, at(70)});
        tree.key({VK_END, true});
        tree.pointer({Kind::up, at(70), Mouse::left});
        require(!divider->state().pressed && divider->value() == 44 && finished == 10, "End lost the final drag size");
        tree.pointer({Kind::down, at(46), Mouse::left});
        tree.pointer({Kind::move, at(32)});
        root->remove(*divider);
        require(!divider->state().pressed && divider->value() == 30 && finished == 10, "Detaching committed a drag");
    }
}

int progress(const testing::Options&) {
    auto bar = std::make_shared<ui::Progress>(L"Export", 5, 25);
    ElementTree tree(bar);
    tree.set_viewport({150, 12});
    require(!tree.next_focus() && !bar->value() && bar->accessibility()->controlType == UIA_ProgressBarControlTypeId,
            "Busy indicator is focusable or has a value");
    bar->set_value(10);
    const auto& range = std::get<ElementAccessibility::RangeValue>(bar->accessibility()->value);
    require(!range.set && range.minimum == 5 && range.maximum == 25 && range.value == 10, "Not a read-only range");
    (void)tree.take_dirty_bounds();
    bar->set_value(10);
    require(!tree.take_dirty_bounds(), "Same progress value repainted");
    bar->set_value(25);
    require(tree.take_dirty_bounds() && bar->value() == 25, "Progress did not repaint");
    require(testing::throws<std::invalid_argument>([&] { bar->set_value(26); }) && bar->value() == 25,
            "Out-of-range progress changed the indicator");
    bar->set_value(std::nullopt);
    require(std::holds_alternative<std::monostate>(bar->accessibility()->value), "Busy indicator exposed a range");
    require(testing::throws<std::invalid_argument>([] { ui::Progress invalid{L"Bad", 2, 2}; }),
            "Progress accepted an empty range");
    return 0;
}

int behaviour(const testing::Options&) {
    int calls{};
    std::shared_ptr<ui::Command> counted;
    counted = std::make_shared<ui::Command>([n = 0, &calls, &counted]() mutable {
        calls = ++n;
        if (n == 2) { counted.reset(); }
    });
    require(counted->execute() && counted->execute() && calls == 2 && !counted, "A command lost its state between calls");
    radio_group();
    toggle_drag();
    splitter();
    ui::Observable<int> number{0};
    std::vector<int> changes;
    auto watch = number.on_change([&](int value) { changes.push_back(value); });
    number.set(2);
    number.set(2);
    watch.disconnect();
    number.set(3);
    require(changes == std::vector<int>{2}, "Observable duplicate or stale subscription");

    int clicks{};
    auto cmd = std::make_shared<ui::Command>([&] { ++clicks; });
    auto button = std::make_shared<ui::Button>(L"Apply", cmd);
    auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
    auto toggle = std::make_shared<ui::Toggle>(L"Mute");
    auto slider = std::make_shared<ui::Slider>(L"Volume", 0, 100, 25);
    root->add(button); root->add(toggle); root->add(slider);
    ElementTree tree(root);
    tree.set_viewport({160, 100});
    using Kind = PointerEvent::Kind;
    using Mouse = PointerEvent::Button;
    tree.pointer({Kind::down, {8, 8}, Mouse::left});
    require(button->state().pressed && button->state().focused, "Press or focus missing");
    tree.pointer({Kind::move, {8, 42}});
    require(!button->state().pressed && toggle->state().hovered, "Dragging off a button");
    tree.pointer({Kind::up, {8, 42}, Mouse::left});
    require(!clicks && !toggle->checked(), "Release activated a different control");
    const KeyEvent repeat{VK_SPACE, true, false, false, false, 1L << 30};
    tree.key({VK_SPACE, true});
    require(tree.key(repeat) && button->state().pressed && !clicks, "Repeating Space disturbed a press");
    tree.key({VK_SPACE, false});
    require(clicks == 1, "Keyboard activation");
    for (const auto key : {KeyEvent{VK_SPACE, false, false, true}, KeyEvent{VK_SPACE, false, false, false, true}}) {
        require(!tree.key({VK_SPACE, true, false, key.control, key.alt}), "A modified Space press was handled");
        tree.key(repeat);
        tree.key({VK_SPACE, false});
        require(clicks == 1, "A repeat armed Space after a modifier was released");
        tree.key({VK_SPACE, true});
        require(button->state().pressed, "Space did not press the button");
        tree.key(key);
        require(!button->state().pressed && clicks == 1, "A modified Space release left the button pressed or activated it");
        tree.pointer({Kind::down, {8, 8}, Mouse::left});
        tree.key(key);
        require(button->state().pressed, "Releasing Space cancelled the pointer press");
        tree.pointer({Kind::up, {8, 42}, Mouse::left});
    }
    cmd->enabled.set(false);
    require(button->state().disabled && !button->focused() && !cmd->execute(), "Disabled command");
    button->set_enabled(false);
    cmd->enabled.set(true);
    require(button->state().disabled, "Command availability erased a local disabled state");
    tree.pointer({Kind::down, {8, 42}, Mouse::left});
    tree.pointer({Kind::up, {8, 42}, Mouse::left});
    require(toggle->checked() && toggle->state().selected, "Toggle did not latch");
    tree.pointer({Kind::down, {80, 78}, Mouse::left});
    tree.pointer({Kind::move, {190, 10}});
    tree.pointer({Kind::up, {190, 10}, Mouse::left});
    require(slider->value() == 100 && !slider->state().pressed, "Slider drag capture");
    tree.key({VK_LEFT, true});
    require(slider->value() == 99, "Slider keyboard value");

    // Track inset maps endpoint thumbs to minimum/maximum without shifting value on press.
    {
        for (const float bad : {-1.f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
            require(testing::throws<std::invalid_argument>([&] { slider->set_track_inset(bad); }),
                "Slider accepted an invalid track inset");
        }
        auto insetH = std::make_shared<ui::Slider>(L"Zoom", 0, 100, 0);
        insetH->set_preferred_size({118, 32});
        insetH->set_track_inset(9);
        require(insetH->track_inset() == 9.f, "Slider did not store track inset");
        ElementTree hTree(insetH);
        hTree.set_viewport({118, 32});
        hTree.update_layout();
        hTree.pointer({Kind::down, {9, 16}, Mouse::left});
        require(insetH->value() == 0, "Pressing inset slider thumb at minimum shifted value");
        hTree.pointer({Kind::move, {59, 16}});
        require(std::abs(insetH->value() - 50) < 1e-6, "Inset slider midpoint mismatch");
        hTree.pointer({Kind::move, {109, 16}});
        require(insetH->value() == 100, "Inset slider maximum endpoint mismatch");
        hTree.pointer({Kind::move, {2, 16}});
        require(insetH->value() == 0, "Inset slider leading margin did not clamp to minimum");
        hTree.pointer({Kind::move, {116, 16}});
        require(insetH->value() == 100, "Inset slider trailing margin did not clamp to maximum");
        hTree.pointer({Kind::up, {109, 16}, Mouse::left});

        // Vertical inset slider and narrow fallback (length <= 2 * inset).
        auto insetV = std::make_shared<ui::Slider>(L"Level", 0, 100, 0, 1, 10, layout::Axis::vertical);
        insetV->set_preferred_size({32, 118});
        insetV->set_track_inset(9);
        ElementTree vTree(insetV);
        vTree.set_viewport({32, 118});
        vTree.update_layout();
        vTree.pointer({Kind::down, {16, 109}, Mouse::left});
        require(insetV->value() == 0, "Vertical inset slider minimum shifted on press");
        vTree.pointer({Kind::move, {16, 9}});
        require(insetV->value() == 100, "Vertical inset slider maximum mismatch");
        vTree.pointer({Kind::up, {16, 9}, Mouse::left});

        vTree.set_viewport({32, 12});
        vTree.update_layout();
        vTree.pointer({Kind::down, {16, 6}, Mouse::left});
        vTree.pointer({Kind::up, {16, 6}, Mouse::left});
        require(std::isfinite(insetV->value()) && std::abs(insetV->value() - 50) < 1e-6,
            "Narrow inset slider did not fall back cleanly");
    }
    return 0;
}

// A slider reports the value that a drag ends with, once, and what keys and UI Automation set.
void slider_commits() {
    auto slider = std::make_shared<ui::Slider>(L"Volume", 0, 100, 50);
    slider->set_preferred_size({100, 32});
    ElementTree tree(slider);
    tree.set_viewport({100, 32});
    tree.update_layout();
    std::vector<double> values, commits;
    bool dragging{};
    auto changed = slider->on_change([&](double value) {
        values.push_back(value);
        require(slider->state().pressed == dragging, "A change did not tell whether it was a step of a drag");
    });
    auto committed = slider->on_commit([&](double value) {
        require(value == slider->value() && !slider->state().pressed, "A value was committed before the drag ended");
        commits.push_back(value);
    });
    using Kind = PointerEvent::Kind;
    using Mouse = PointerEvent::Button;
    const auto pointer = [&](Kind kind, float x) {
        dragging = true;
        tree.pointer({kind, {x, 16}, kind == Kind::move ? Mouse::none : Mouse::left});
        dragging = slider->state().pressed;
    };
    const auto expect = [&](std::vector<double> changes, std::vector<double> ends, const char* message) {
        require(values == changes && commits == ends, message);
        values.clear();
        commits.clear();
    };
    pointer(Kind::down, 20);
    pointer(Kind::move, 30);
    pointer(Kind::move, 40);
    expect({20, 30, 40}, {}, "A drag was committed before its end");
    pointer(Kind::up, 40);
    expect({}, {40}, "A drag that ended where it was last seen was not committed once");
    pointer(Kind::down, 40);
    pointer(Kind::up, 40);
    expect({}, {}, "A press without a change was committed");
    pointer(Kind::down, 40);
    pointer(Kind::up, 60);
    expect({60}, {60}, "The last position of a drag was not committed");
    pointer(Kind::down, 60);
    pointer(Kind::move, 80);
    pointer(Kind::move, 60);
    pointer(Kind::up, 60);
    expect({80, 60}, {60}, "A drag that came back was not committed");
    pointer(Kind::down, 60);
    pointer(Kind::move, 70);
    slider->set_enabled(false);
    expect({70}, {}, "A lost capture ran a handler at once");
    tree.update_layout();
    expect({}, {70}, "A drag that lost the capture was not committed");
    pointer(Kind::up, 90);
    slider->set_enabled(true);
    tree.update_layout();
    expect({}, {}, "A release after the drag had ended changed something");
    pointer(Kind::down, 70);
    pointer(Kind::move, 80);
    slider->set_enabled(false);
    slider->set_enabled(true);
    pointer(Kind::down, 80);
    expect({80}, {80}, "A lost drag was not committed before the next");
    pointer(Kind::up, 80);
    expect({}, {}, "The next press committed it again");
    pointer(Kind::down, 80);
    pointer(Kind::move, 90);
    slider->set_enabled(false);
    dragging = false;
    slider->set_value(80);
    tree.update_layout();
    slider->set_enabled(true);
    expect({90, 80}, {}, "A value of the application was committed for the drag before it");
    pointer(Kind::down, 80);
    pointer(Kind::move, 90);
    slider->set_enabled(false);
    dragging = false;
    slider->set_accessible_value(80);
    tree.update_layout();
    slider->set_enabled(true);
    expect({90}, {}, "A value that only the accessibility got was committed for the drag before it");
    require(slider->request_focus(), "Slider focus");
    tree.key({VK_RIGHT, true});
    tree.key({VK_END, true});
    tree.key({VK_END, true});
    expect({81, 100}, {81, 100}, "Keys were not committed once for each change");
    // Keys during a drag belong to it.
    pointer(Kind::down, 40);
    tree.key({VK_RIGHT, true});
    tree.key({VK_RIGHT, true});
    expect({40, 41, 42}, {}, "A key ended the drag");
    pointer(Kind::up, 40);
    expect({40}, {40}, "A drag with keys was not committed with its last value");
    pointer(Kind::down, 40);
    tree.key({VK_RIGHT, true});
    slider->set_enabled(false);
    tree.update_layout();
    slider->set_enabled(true);
    expect({41}, {41}, "A key in a drag without the pointer moving was not committed");
    dragging = false;
    require(slider->request_focus(), "Slider focus again");
    std::get<ElementAccessibility::RangeValue>(slider->accessibility()->value).set(10);
    expect({10}, {10}, "UI Automation did not commit its value");
    slider->set_value(30);
    expect({30}, {}, "A value of the application was committed");
    {
        auto failing = slider->on_change([](double) { throw std::runtime_error("A handler failed"); });
        pointer(Kind::down, 30);
        bool failed{};
        try { pointer(Kind::up, 60); } catch (const std::runtime_error&) { failed = true; }
        require(failed && !slider->state().pressed, "A drag went on after a handler failed at its end");
    }
    pointer(Kind::move, 90);
    tree.update_layout();
    expect({60}, {60}, "A drag whose handler failed at its end did not keep its last value");
    // Removed during a drag.
    auto root = std::make_shared<Element>();
    auto pane = std::make_shared<Element>();
    root->add(pane);
    auto moving = std::make_shared<ui::Slider>(L"Balance", 0, 100, 50);
    moving->set_preferred_size({100, 32});
    pane->add(moving);
    unsigned ends{};
    auto end = moving->on_commit([&](double) { ++ends; });
    {
        ElementTree other(root);
        other.set_viewport({100, 32});
        for (const bool gone : {true, false}) {
            other.pointer({Kind::down, {gone ? 20.f : 60.f, 16}, Mouse::left});
            if (gone) { root->remove(*pane); other.update_layout(); root->add(pane); }
        }
    }
    require(!ends, "A slider was committed after it was removed, or by the end of its tree");
}

// A drag that lost the capture is reported by the next update or never: not while the slider is hidden,
// and not when it shows again.
void slider_commits_while_shown() {
    struct Other final : Element {   // Its callback runs before that of the slider.
        Other() { observe_layout(); set_hit_testable(false); }
        std::function<void()> act;
        void on_layout_updated() override { if (const auto now = std::exchange(act, {})) { now(); } }
    };
    using Kind = PointerEvent::Kind;
    using Mouse = PointerEvent::Button;
    auto root = std::make_shared<Element>();
    auto pane = std::make_shared<Element>();
    auto slider = std::make_shared<ui::Slider>(L"Volume", 0, 100, 0);
    auto other = std::make_shared<Other>();
    slider->set_preferred_size({100, 32});
    pane->add(slider);
    root->add(pane);
    root->add(other);
    ElementTree tree(root);
    tree.set_viewport({100, 32});
    std::vector<double> commits;
    auto committed = slider->on_commit([&](double value) { commits.push_back(value); });
    const auto drag = [&](float x) {
        slider->set_enabled(true);
        slider->set_value(0);   // A press without a change is no drag to report.
        tree.update_layout();
        commits.clear();
        tree.pointer({Kind::down, {x, 16}, Mouse::left});
        require(x != 0 && slider->state().pressed && slider->value() == x, "The drag did not change the value");
    };
    const auto during_update = [&](std::function<void()> act) {
        other->act = std::move(act);
        other->invalidate_measure();
    };
    enum class Hidden { by_itself, before_update, during_update };
    for (Element* hidden : {static_cast<Element*>(slider.get()), pane.get()}) {
        for (const auto when : {Hidden::by_itself, Hidden::before_update, Hidden::during_update}) {
            drag(20);
            if (when != Hidden::by_itself) { slider->set_enabled(false); }   // Takes the capture first.
            if (when == Hidden::during_update) { during_update([&] { hidden->set_collapsed(true); }); }
            else { hidden->set_collapsed(true); }
            tree.update_layout();
            require(hidden->collapsed() && !slider->state().pressed && commits.empty(), "A hidden slider was committed");
            // The application can come back to the same value meanwhile.
            slider->set_value(80);
            tree.update_layout();
            slider->set_value(20);
            hidden->set_collapsed(false);
            tree.update_layout();
            require(commits.empty(), "Showing a slider again committed an earlier drag");
        }
        // Shown again by the time of the next update, it was never away.
        drag(60);
        hidden->set_collapsed(true);
        hidden->set_collapsed(false);
        tree.update_layout();
        tree.update_layout();
        require(commits == std::vector{60.}, "A drag was not committed once by the next update");
    }
    // An update that failed before it came to the slider goes on with the next.
    drag(30);
    slider->set_enabled(false);
    during_update([] { throw std::runtime_error("A layout callback failed"); });
    bool failed{};
    try { tree.update_layout(); } catch (const std::runtime_error&) { failed = true; }
    require(failed && commits.empty(), "The layout callback did not fail before the slider");
    tree.update_layout();
    require(commits == std::vector{30.}, "A drag was forgotten after another element failed");
}

void labels() {
    auto button = std::make_shared<ui::Button>(L"Hi", [] {});
    auto row = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack, layout::Axis::horizontal});
    row->add(button);
    ElementTree tree(row);
    tree.set_viewport({400, 80});
    button->set_label_measure([](std::wstring_view text) { return layout::Size{20.f * text.size(), 26}; });
    tree.update_layout();
    require(button->bounds().width == 96, "Short label overrode preferred size");
    button->set_name(L"Download");
    tree.update_layout();
    require(button->bounds().width == 160 && button->accessibility()->name == L"Download" &&
            button->accessibility()->invoke, "Rename lost size, name or invocation");
    button->set_label_measure({});
    tree.update_layout();
    require(button->bounds().width == 96, "Clearing label measurement kept old width");
    ui::Dropdown picker(L"Old", ui::Items::strings({L"A"}));
    picker.set_name(L"New");
    require(picker.popup().name() == L"New", "Picker list kept its old name");
}

int style(const testing::Options&) {
    labels();
    slider_commits();
    slider_commits_while_shown();
    Appearance dark;
    dark.dark = true;
    dark.accent = 0xffd700;
    dark.textScale = 1.5f;
    auto t = ui::StyleTokens::from(dark);
    require(t.foreground == 0xffffff && t.background == 0x2b2b2b && t.accent == 0xffd700 &&
        t.accentForeground == 0x000000 && t.fontSize == 21, "Dark appearance tokens");
    Appearance contrast;
    contrast.highContrast = true;
    contrast.colors = {.window = 0x000000, .windowText = 0xfffffe, .buttonFace = 0x000001, .buttonText = 0xffff00,
        .highlight = 0x00ffff, .highlightText = 0x000002, .grayText = 0x00ff00, .hotlight = 0x8080ff};
    t = ui::StyleTokens::from(contrast);
    require(t.background == 0x000001 && t.hover == 0x000001 && t.foreground == 0xffff00 && t.accent == 0x00ffff &&
        t.accentForeground == 0x000002 && t.disabled == 0x00ff00 && t.focus == 0xfffffe, "High contrast tokens");

    const ui::StyleTokens brand{0x111111, 0x222222, 0x333333};
    auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
    auto scope = std::make_shared<ui::StyleScope>(brand, ElementLayout{ElementLayout::Kind::stack});
    auto inherits = std::make_shared<ui::Button>(L"Inherits", [] {});
    auto own = std::make_shared<ui::Button>(L"Own", [] {});
    own->set_tokens(ui::StyleTokens{0x444444});
    auto panel = std::make_shared<ui::ScrollView>(L"Panel");
    auto inner = std::make_shared<ui::Toggle>(L"Inner");
    panel->set_content(inner);
    panel->set_tokens(ui::StyleTokens{0x555555});
    auto outside = std::make_shared<ui::Slider>(L"Outside", 0, 1, 0);
    scope->add(inherits);
    scope->add(own);
    scope->add(panel);
    root->add(scope);
    root->add(outside);
    ElementTree tree(root);
    require(inherits->tokens() == brand && own->tokens().foreground == 0x444444 && inner->tokens().foreground == 0x555555 &&
        outside->tokens() == ui::StyleTokens{}, "Tokens were not inherited from the nearest ancestor with tokens");
    scope->set_tokens(std::nullopt);
    own->set_tokens(std::nullopt);
    require(inherits->tokens() == ui::StyleTokens{} && own->tokens() == ui::StyleTokens{} && !own->own_tokens(),
        "Clearing tokens did not inherit again");
    return 0;
}

int scrollbar(const testing::Options&) {
    using Kind = PointerEvent::Kind;
    using Mouse = PointerEvent::Button;
    auto view = std::make_shared<ui::ScrollView>(L"Messages", layout::Axis::vertical, 100);
    auto content = std::make_shared<Element>();
    content->set_preferred_size({96, 400});
    view->set_content(content);
    ElementTree tree(view);
    tree.set_viewport({96, 100});
    tree.update_layout();
    // The track spans 96 DIPs below a 2 DIP inset, and the thumb shows 100 of 400 DIPs: 24 long.
    require(view->scroll_limit() == 300 && tree.hit_test({90, 50}) == view.get() && tree.hit_test({40, 50}) == content.get(),
        "The scrollbar did not claim its edge");
    tree.pointer({Kind::down, {90, 10}, Mouse::left});
    tree.pointer({Kind::move, {90, 46}});
    tree.update_layout();
    require(view->scroll_offset() == 150, "Dragging the thumb half way did not scroll half way");
    tree.pointer({Kind::move, {90, 500}});
    tree.pointer({Kind::up, {90, 500}, Mouse::left});
    tree.update_layout();
    require(view->scroll_offset() == 300, "Dragging past the end did not stop at the limit");
    tree.pointer({Kind::down, {90, 5}, Mouse::left});
    tree.pointer({Kind::up, {90, 5}, Mouse::left});
    tree.update_layout();
    require(view->scroll_offset() == 200, "A press on the track above the thumb did not page up");
    tree.pointer({PointerEvent::Kind::wheel, {40, 50}, Mouse::none, 1});
    tree.update_layout();
    require(view->scroll_offset() < 200, "Wheel scrolling stopped working");
    view->set_scrollbar(false);
    require(tree.hit_test({90, 50}) == content.get(), "A hidden scrollbar claimed the pointer");
    view->set_scrollbar(true);
    view->set_scroll_offset(0);
    tree.update_layout();
    tree.pointer({Kind::down, {90, 10}, Mouse::left});
    content->set_cursor(Cursor::text);
    content->set_preferred_size({96, 80});
    tree.update_layout();
    require(view->scroll_limit() == 0 && tree.hit_test({90, 50}) == content.get(), "Content that fits showed a scrollbar");

    require(tree.cursor_at({40, 50}) == Cursor::text, "A vanished scrollbar kept the pointer");
    tree.pointer({Kind::up, {90, 10}, Mouse::left});
    content->set_preferred_size({96, 400});
    tree.update_layout();
    tree.pointer({Kind::move, {90, 90}});
    require(view->scroll_offset() == 0, "The scrollbar resumed dragging after button release");

    content->set_focusable(true);
    require(tree.focus(content.get()), "Could not focus the scroll content");
    auto replacement = std::make_shared<Element>();
    {
        ElementTree other(replacement);
        require(testing::throws<std::invalid_argument>([&] { view->set_content(replacement); }) &&
            content->parent() == view.get() && tree.focused() == content.get(),
            "Rejecting another tree's root displaced the focused content");
    }
    view->set_content(replacement);
    require(!content->parent() && replacement->parent() == view.get() && !tree.focused(),
        "Replacing the content retained the previous child or its focus");
    view->set_content(nullptr);
    require(view->children().empty() && !replacement->parent(), "The view kept its cleared content");

    // ScrollView hover and scrollbar transitions must only invalidate what changes.
    for (const auto axis : {layout::Axis::vertical, layout::Axis::horizontal}) {
        const bool vertical = axis == layout::Axis::vertical;
        auto scroller = std::make_shared<ui::ScrollView>(L"Scoped", axis, 100);
        auto body = std::make_shared<Element>();
        body->set_preferred_size(vertical ? layout::Size{96, 400} : layout::Size{400, 96});
        scroller->set_content(body);
        ElementTree scoped(scroller);
        scoped.set_viewport(vertical ? layout::Size{96, 100} : layout::Size{100, 96});
        scoped.update_layout();
        (void)scoped.take_dirty_bounds();

        const layout::Point inBody{40, 40};
        const layout::Point onBar = vertical ? layout::Point{90, 10} : layout::Point{10, 90};
        const auto in_gutter = [&](const std::optional<layout::Rect>& r) {
            return r && (vertical ? (r->x >= 84 && r->width <= 12) : (r->y >= 84 && r->height <= 12));
        };
        scoped.pointer({Kind::move, inBody});
        require(!scoped.take_dirty_bounds(), "Hovering a ScrollView body without a renderer invalidated the viewport");
        scoped.pointer({Kind::move, onBar});
        require(in_gutter(scoped.take_dirty_bounds()), "Hovering the scrollbar invalidated outside its gutter");
        require(scoped.focus(scroller.get()), "Scoped ScrollView did not take focus");
        (void)scoped.take_dirty_bounds();
        scoped.pointer({Kind::down, onBar, Mouse::left});
        require(in_gutter(scoped.take_dirty_bounds()), "Starting a scrollbar drag invalidated outside its gutter");
        scoped.pointer({Kind::up, onBar, Mouse::left});
        require(in_gutter(scoped.take_dirty_bounds()), "Ending a scrollbar drag invalidated outside its gutter");
        scoped.pointer({Kind::move, inBody});
        require(in_gutter(scoped.take_dirty_bounds()), "Leaving the scrollbar invalidated outside its gutter");
        scoped.pointer_leave();
        require(!scoped.take_dirty_bounds(), "Leaving a ScrollView body without a renderer invalidated the viewport");

        // Leaving directly from the scrollbar gutter still repaints only the gutter.
        scoped.pointer({Kind::move, onBar});
        (void)scoped.take_dirty_bounds();
        scoped.pointer_leave();
        require(in_gutter(scoped.take_dirty_bounds()), "Leaving from the scrollbar invalidated outside its gutter");

        // A background or overlay renderer receives hovered(), so body hover must still repaint.
        scroller->set_renderer([](ScopedSurfaceDraw&, const ui::Control&, ui::State, const ui::StyleTokens&) {});
        (void)scoped.take_dirty_bounds();
        scoped.pointer({Kind::move, inBody});
        const auto bgDirty = scoped.take_dirty_bounds();
        require(bgDirty && bgDirty->width >= 96 && bgDirty->height >= 96,
            "ScrollView with a background renderer skipped hover invalidation");
        scroller->set_renderer({});
        scroller->set_overlay_renderer([](ScopedSurfaceDraw&, const ui::Control&, ui::State, const ui::StyleTokens&) {});
        (void)scoped.take_dirty_bounds();
        scoped.pointer_leave();
        const auto ovDirty = scoped.take_dirty_bounds();
        require(ovDirty && ovDirty->width >= 96 && ovDirty->height >= 96,
            "ScrollView with an overlay renderer skipped hover invalidation");
        scroller->set_overlay_renderer({});
        scroller->set_scrollbar_renderer([](ScopedSurfaceDraw&, const ui::ScrollView&,
            const ui::ScrollView::Scrollbar&, const ui::StyleTokens&) {});
        (void)scoped.take_dirty_bounds();
        scoped.pointer({Kind::move, inBody});
        const auto sbBodyDirty = scoped.take_dirty_bounds();
        require(sbBodyDirty && sbBodyDirty->width >= 96 && sbBodyDirty->height >= 96,
            "ScrollView with a custom scrollbar renderer skipped body hover invalidation");
        scoped.pointer({Kind::move, onBar});
        const auto sbBarDirty = scoped.take_dirty_bounds();
        require(sbBarDirty && sbBarDirty->width >= 96 && sbBarDirty->height >= 96,
            "ScrollView with a custom scrollbar renderer clipped scrollbar hover invalidation to the gutter");
        scoped.pointer({Kind::down, onBar, Mouse::left});
        const auto sbDragDirty = scoped.take_dirty_bounds();
        require(sbDragDirty && sbDragDirty->width >= 96 && sbDragDirty->height >= 96,
            "ScrollView with a custom scrollbar renderer clipped scrollbar drag invalidation to the gutter");
        scoped.pointer({Kind::up, onBar, Mouse::left});
        const auto sbReleaseDirty = scoped.take_dirty_bounds();
        require(sbReleaseDirty && sbReleaseDirty->width >= 96 && sbReleaseDirty->height >= 96,
            "ScrollView with a custom scrollbar renderer clipped scrollbar release invalidation to the gutter");
    }

    for (auto axis : {layout::Axis::vertical, layout::Axis::horizontal}) {
        const bool vertical = axis == layout::Axis::vertical;
        auto panel = std::make_shared<ui::ScrollView>(L"Panel", axis, 100);
        auto page = std::make_shared<Element>();
        page->set_preferred_size({400, 400});
        panel->set_content(page);
        ElementTree keys(panel);
        keys.set_viewport(vertical ? layout::Size{80, 100} : layout::Size{100, 80});
        keys.update_layout();
        require(panel->scrollbar_gutter() == 12.f, "Overflowing ScrollView did not report its scrollbar gutter");
        panel->set_scrollbar(false);
        require(panel->scrollbar_gutter() == 0.f, "Hidden scrollbar still reported a gutter");
        panel->set_scrollbar(true);
        keys.set_viewport({500, 500});
        keys.update_layout();
        require(panel->scrollbar_gutter() == 0.f, "Non-overflowing ScrollView reported a scrollbar gutter");
        keys.set_viewport(vertical ? layout::Size{80, 100} : layout::Size{100, 80});
        keys.update_layout();
        require(keys.focus(panel.get()), "The scroll view did not accept focus");
        const unsigned forward = vertical ? VK_DOWN : VK_RIGHT, back = vertical ? VK_UP : VK_LEFT;
        const unsigned across = vertical ? VK_RIGHT : VK_DOWN;
        require(!keys.key({forward, false}) && !keys.key({forward, true, true}) &&
            !keys.key({across, true}) && !panel->scroll_offset(),
            "Scrolling consumed an unrelated key");
        require(keys.key({forward, true}) && panel->scroll_offset() == 16 &&
            keys.key({back, true}) && !panel->scroll_offset() && !keys.key({back, true}),
            "Arrow keys did not scroll one step or bubble at the start");
        require(keys.key({VK_END, true}) && panel->scroll_offset() == 300 && !keys.key({forward, true}) &&
            keys.key({VK_PRIOR, true}) && panel->scroll_offset() == 200 &&
            keys.key({VK_NEXT, true}) && panel->scroll_offset() == 300 &&
            keys.key({VK_HOME, true}) && !panel->scroll_offset(), "Paging or scrolling to the ends failed");

        keys.set_viewport({24, 24});
        keys.update_layout();
        panel->set_scroll_offset(100);
        page->set_cursor(Cursor::text);
        const auto thumb = vertical ? layout::Point{21, 10} : layout::Point{10, 21};
        require(keys.pointer({Kind::down, thumb, Mouse::left}) && keys.pointer({Kind::move, {20, 20}}) &&
            panel->scroll_offset() == 100, "Dragging a full-track thumb jumped to the start");
        keys.pointer({Kind::up, {20, 20}, Mouse::left});
        require(keys.cursor_at({4, 4}) == Cursor::text, "A full-track thumb retained capture");
    }
    return 0;
}

int context(const testing::Options&) {
    {
        auto rows = std::make_shared<ui::List>(L"Rows", ui::Items::strings({L"A", L"B", L"C", L"D", L"E", L"F"}), 20, 100);
        rows->set_layout({.kind = ElementLayout::Kind::scroll, .viewportLength = 100, .padding = {8, 20, 4, 0}});
        ElementTree tree(rows);
        tree.set_viewport({200, 100});
        tree.update_layout();
        tree.pointer({PointerEvent::Kind::down, {12, 24}, PointerEvent::Button::left});
        tree.pointer({PointerEvent::Kind::up, {12, 24}, PointerEvent::Button::left});
        require(rows->selected() == 0, "Padding moved the click to another row");
        tree.context_menu(layout::Point{12, 24});
        require(rows->selected() == 0 && rows->visible_rows().end == 4, "The context menu changed rows");
        require(!rows->index_at({12, 8}) && !rows->index_at({4, 24}) && !rows->index_at({197, 24}), "Padding hit a row");
        tree.key({VK_NEXT, true});
        tree.update_layout();
        require(rows->current() == 4 && rows->scroll_offset() == 20 && rows->index_at({12, 24}) == 1,
            "Paging or hit testing ignored the content viewport");
    }
    ui::ContextMenu menu(L"Edit", {});
    for (float width : {0.f, -1.f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        require(testing::throws<std::invalid_argument>([&] { ui::ContextMenu invalid(L"Edit", {}, 20, 200, width); }) &&
            testing::throws<std::invalid_argument>([&] { menu.set_width(width); }), "Invalid menu width was accepted");
    }

    auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
    auto button = std::make_shared<ui::Button>(L"Reply", [] {});
    auto list = std::make_shared<ui::List>(L"Messages", ui::Items::strings({L"A", L"B", L"C", L"D", L"E", L"F"}), 24, 96);
    root->add(button);
    root->add(list);
    ElementTree tree(root);
    tree.set_viewport({120, 128});
    require(!tree.context_menu(layout::Point{8, 8}), "A control without subscribers handled a request");
    std::vector<ContextMenuEvent> buttonMenus, listMenus;
    auto onButton = button->on_context_requested([&](const ContextMenuEvent& e) { buttonMenus.push_back(e); });
    auto onList = list->on_context_requested([&](const ContextMenuEvent& e) { listMenus.push_back(e); });
    require(tree.context_menu(layout::Point{8, 8}) && buttonMenus.size() == 1 && !buttonMenus[0].keyboard,
        "The button's subscriber missed a click's request");
    // The list starts 32 DIPs down, below the button; its fourth row spans 72 to 96 DIPs inside it.
    require(tree.context_menu(layout::Point{8, 32 + 80}) && list->selected() == 3 && listMenus.size() == 1,
        "A right click did not select the row under it");
    require(list->request_focus() && tree.context_menu(std::nullopt) && listMenus.size() == 2 &&
        listMenus[1].keyboard && listMenus[1].position.y == 96, "A keyboard request was not placed at the selected row");
    const auto checkMenu = [&](std::size_t row, float offset, float y) {
        require(list->select(row), "Selecting the context row failed");
        list->set_scroll_offset(offset);
        const auto count = listMenus.size();
        require(tree.context_menu(std::nullopt) && listMenus.size() == count + 1 && listMenus.back().position.y == y &&
            list->selected() == row && list->scroll_offset() == offset, "A keyboard menu missed the visible list");
    };
    checkMenu(5, 0, 96);
    checkMenu(5, 36, 96);
    checkMenu(0, 48, 96);
    checkMenu(0, 12, 12);
    onButton.disconnect();
    require(!tree.context_menu(layout::Point{8, 8}), "A disconnected subscriber still handled requests");
    return 0;
}

void incremental_heights() {
    using Range = ui::List::RowRange;
    std::size_t heights{}, separators{}, labels{};
    float preview = 20;
    ui::Items items{1'000'000, [&](std::size_t i) { ++labels; return std::to_wstring(i); }};
    items.separator = [&](std::size_t i) { ++separators; return i == 0; };
    items.height = [&](std::size_t i) { ++heights; return i == 1 ? preview : 20.f; };
    auto list = std::make_shared<ui::List>(L"Mail", items, 20, 100, ui::ListRole::list, ui::ListSelection::multiple);
    ElementTree tree(list);
    tree.set_viewport({200, 100});
    list->set_scroll_offset(10'000'005);
    list->select(42);
    list->select(500'001, SelectionAction::add);
    tree.update_layout();
    require(list->request_focus(), "List focus");
    auto* second = tree.hit_test({8, 20});
    auto changes = list->on_selection([](ui::List::Index) { require(false, "A height change raised selection"); });
    heights = separators = labels = 0;
    preview = 44;
    require(list->refresh_heights({1, 2}), "Missed row height change");
    tree.update_layout();
    require(heights == 1 && !separators && !labels, "One resize queried unrelated row data");
    require(list->visible_rows() == Range{500'000, 500'006} && list->scroll_offset() == 10'000'029 &&
        list->scroll_limit() == 19'999'924, "Resizing above the viewport moved the anchor or lost extent");
    require(second && tree.hit_test({8, 20}) == second && list->focused() && list->current() == 500'001 &&
        list->selection_anchor() == 500'001 && std::ranges::equal(list->selected_rows(), std::array{42u, 500'001u}),
        "Resizing replaced a row or changed focus or selection");
    require(!list->refresh_heights({1, 2}) && !list->refresh_heights({2, 2}) && heights == 2, "Unchanged range");
    preview = 0.25f;
    bool rejected{};
    try { list->refresh_heights({1, 2}); } catch (const std::length_error&) { rejected = true; }
    require(rejected && list->row_bounds(1).height == 44 && list->row_bounds(500'000).y == 10'000'024,
        "An unrepresentable row left a partial update");
}

void height_batch() {
    std::array<float, 70> sizes;
    sizes.fill(20);
    ui::Items items{sizes.size(), [](std::size_t i) { return std::to_wstring(i); }};
    items.height = [&](std::size_t i) { return sizes.at(i); };
    auto list = std::make_shared<ui::List>(L"Rows", items);
    ElementTree tree(list);
    tree.set_viewport({180, 100});
    list->set_scroll_offset(635);
    tree.update_layout();
    list->animate_rows({33, 35}, false, std::chrono::milliseconds{0}, {});
    sizes[31] = 10;
    sizes[32] = std::numeric_limits<float>::quiet_NaN();
    bool rejected{};
    try { list->refresh_heights({31, 33}); } catch (const std::invalid_argument&) { rejected = true; }
    require(rejected && list->row_bounds(31).height == 20 && list->row_bounds(33).height == 0,
        "A bad batch changed geometry or cancelled disclosure");
    sizes[32] = 30;
    require(list->refresh_heights({31, 33}), "Missed a batch with unchanged total height");
    tree.update_layout();
    require(list->visible_rows().first == 31 && list->row_bounds(32).y == 630 && list->index_at({8, 1}) == 32 &&
        list->row_bounds(33).height == 20 && list->scroll_limit() == 1300, "Shrinking the anchor or restoring disclosure");
    auto* anchor = tree.hit_test({8, 0});
    require(anchor && anchor->accessibility() && anchor->accessibility()->name == L"31",
        "Shrinking the anchor lost the visible part of the row");
    for (auto range : {ui::List::RowRange{10, 9}, ui::List::RowRange{70, 71}}) {
        rejected = false;
        try { list->refresh_heights(range); } catch (const std::out_of_range&) { rejected = true; }
        require(rejected, "Invalid height range");
    }
    list->set_items(ui::Items::strings({L"Fixed"}));
    require(!list->refresh_heights({0, 1}), "A fixed height changed");
    bool replace{};
    items.height = [&](std::size_t) {
        if (replace) { list->set_items(ui::Items::strings({L"New"})); }
        return replace ? 44.f : 20.f;
    };
    list->set_items(items);
    replace = true;
    require(!list->refresh_heights({31, 33}) && list->items().count == 1 && list->row_bounds(0).height == 32,
        "A height callback applied a stale batch to replacement items");
}

// One height for all rows: any number of them, and nothing about them is read again.
void default_height() {
    using Range = ui::List::RowRange;
    unsigned labels{};
    ui::Items items{1'000'000, [&](std::size_t i) { ++labels; return std::to_wstring(i); }};
    auto list = std::make_shared<ui::List>(L"Mail", items, 20, 100, ui::ListRole::list, ui::ListSelection::multiple);
    ElementTree tree(list);
    tree.set_viewport({200, 100});
    list->select(42);
    list->select(500'001, SelectionAction::add);
    list->set_scroll_offset(10'000'005);
    tree.update_layout();
    require(list->request_focus(), "List focus");
    auto* second = tree.hit_test({8, 20});
    auto changes = list->on_selection([](ui::List::Index) { require(false, "A height change raised selection"); });
    list->animate_rows({500'003, 500'004}, false, std::chrono::milliseconds{0}, {});
    labels = 0;
    list->set_default_row_height(32);
    tree.update_layout();
    require(!labels && list->default_row_height() == 32, "A new height read the rows again");
    require(list->scroll_offset() == 16'000'005 && list->visible_rows() == Range{500'000, 500'004} &&
        list->row_bounds(500'003).height == 32 && list->scroll_limit() == 31'999'900,
        "A new height moved the first visible row, or kept a hidden one");
    require(second && tree.hit_test({8, 30}) == second && list->focused() && list->current() == 500'001 &&
        std::ranges::equal(list->selected_rows(), std::array{42u, 500'001u}), "A new height replaced a row or changed the selection");
    const auto refused = [&](float height) {
        try { list->set_default_row_height(height); } catch (const std::exception&) {
            return list->default_row_height() == 32 && list->scroll_offset() == 16'000'005;
        }
        return false;
    };
    require(refused(0) && refused(-1) && refused(std::numeric_limits<float>::quiet_NaN()) && refused(std::numeric_limits<float>::max()),
        "An impossible height was accepted, or changed the list");

    // Separators keep theirs, and Items::height comes first.
    changes.disconnect();
    auto menu = ui::Items::strings({L"A", L"", L"B"});
    menu.separator = [](std::size_t i) { return i == 1; };
    list->set_items(menu);
    list->set_default_row_height(24);
    tree.update_layout();
    require(list->row_bounds(0).height == 24 && list->row_bounds(1).height == ui::List::separatorHeight &&
        list->row_bounds(2).y == 24 + ui::List::separatorHeight, "A new height changed a separator");
    menu.height = [](std::size_t) { return 40.f; };
    list->set_items(menu);
    list->set_default_row_height(28);
    tree.update_layout();
    require(list->row_bounds(2).y == 80, "A new height replaced the heights of the items");
    list->set_items(ui::Items::strings({L"A", L"B"}));
    tree.update_layout();
    require(list->row_bounds(1).y == 28, "New rows did not take the height");
}

int heights(const testing::Options&) {
    {
        ui::List rows(L"Rows", {});
        float first = 20;
        bool nested{};
        auto items = ui::Items::strings({L"First", L"Second"});
        items.height = [&](std::size_t i) {
            if (i && std::exchange(nested, false)) {
                first = 80;
                require(rows.refresh_heights({0, 1}), "Nested height did not apply");
            }
            return i ? first / 2 : first;
        };
        rows.set_items(items);
        first = 40;
        nested = true;
        require(rows.refresh_heights({0, 2}) && rows.row_bounds(0).height == first && rows.row_bounds(1).height == first / 2,
            "A nested refresh lost a height change");
    }
    incremental_heights();
    height_batch();
    default_height();
    // A 48 DIP heading over two 24 DIP rows, ten times: each group spans 96 DIPs.
    auto items = ui::Items{30, [](std::size_t i) { return L"Row " + std::to_wstring(i); }};
    items.height = [](std::size_t i) { return i % 3 == 0 ? 48.f : 24.f; };
    auto list = std::make_shared<ui::List>(L"Folders", items, 24, 100);
    ElementTree tree(list);
    tree.set_viewport({200, 100});
    tree.update_layout();
    require(list->scroll_limit() == 860 && list->realized_count() == 4, "Rows of their own heights were not laid out");
    const auto* second = tree.hit_test({8, 60});
    require(second && second->viewport_bounds().y == 48 && second->viewport_bounds().height == 24,
        "A row did not take its own height");
    require(list->request_focus(), "List focus");
    tree.key({VK_END, true});
    tree.update_layout();
    require(list->selected() == 29 && list->scroll_offset() == 860, "End did not reveal the last row");
    tree.key({VK_HOME, true});
    tree.key({VK_NEXT, true});
    require(list->selected() == 3, "Page Down did not move a viewport's height");
    tree.key({VK_PRIOR, true});
    require(list->selected() == 0, "Page Up did not move a viewport's height");
    tree.update_layout();
    tree.context_menu(layout::Point{8, 50});
    require(list->selected() == 1, "A right click did not select the row of its own height under it");
    items.height = [](std::size_t) { return 0.f; };
    bool rejected{};
    try { list->set_items(items); } catch (const std::invalid_argument&) { rejected = true; }
    require(rejected, "A row without height was accepted");

    auto unavailable = std::make_shared<ui::Command>([] {});
    unavailable->enabled.set(false);
    auto rows = ui::Items::strings({L"Top", L"A", L"B", L"C", L"More", L"Bottom"});
    rows.height = [](std::size_t) { return 32.f; };
    rows.command = [&](std::size_t i) { return i == 0 || i >= 4 ? unavailable : nullptr; };
    list->set_items(rows);
    require(list->go_to(1) && tree.key({VK_NEXT, true}) && list->selected() == 3,
        "Page Down stopped at disabled rows instead of reaching the last choice");
    require(tree.key({VK_NEXT, true}) && list->selected() == 3, "Page Down moved backwards");
    require(tree.key({VK_PRIOR, true}) && list->selected() == 1, "Page Up missed the first choice");
    require(tree.key({VK_PRIOR, true}) && list->selected() == 1, "Page Up moved forwards");
    return 0;
}

int current(const testing::Options&) {
    // The headings Mail and Work take the keyboard but are never selected.
    auto items = ui::Items::strings({L"Mail", L"Inbox", L"Sent", L"Work", L"Projects", L"Archive"});
    items.selectable = [](std::size_t i) { return i != 0 && i != 3; };
    auto list = std::make_shared<ui::List>(L"Folders", items, 24, 144);
    std::vector<std::size_t> activated;
    std::vector<ContextMenuEvent> menus;
    auto onActivate = list->on_activate([&](std::size_t i) { activated.push_back(i); });
    auto onMenu = list->on_context_requested([&](const ContextMenuEvent& e) { menus.push_back(e); });
    ElementTree tree(list);
    tree.set_viewport({200, 144});
    tree.update_layout();
    require(list->request_focus(), "List focus");
    tree.key({VK_DOWN, true});
    require(list->current() == 0 && !list->selected(), "The keyboard selected a heading or passed it by");
    tree.key({VK_DOWN, true});
    tree.key({VK_DOWN, true});
    tree.key({VK_DOWN, true});
    require(list->current() == 3 && list->selected() == 2, "Moving onto a heading changed the selection");
    tree.key({VK_RETURN, true});
    require(activated == std::vector<std::size_t>{3}, "Enter did not activate the current heading");
    require(!list->select(3) && list->selected() == 2, "A heading could be selected");
    tree.update_layout();
    tree.context_menu(layout::Point{8, 10});
    require(list->current() == 0 && list->selected() == 2, "A right click on a heading selected it");
    require(tree.context_menu(std::nullopt) && menus.size() == 2 && menus[1].position.y == 24,
        "A keyboard request was not placed below the current row");
    const auto* heading = tree.hit_test({8, 10});
    const auto* folder = tree.hit_test({8, 30});
    require(heading && !heading->accessibility()->selected && folder && folder->accessibility()->selected,
        "A heading was exposed as a selection item, or a folder was not");
    tree.text_input(L"p");
    require(list->selected() == 4 && list->current() == 4, "Typing did not select the match after a heading");
    require(list->go_to(3) && list->current() == 3 && list->selected() == 4, "go_to did not rest on a heading");
    list->set_items(items);
    require(!list->current() && !list->selected(), "New items kept the current row");
    return 0;
}

int tree(const testing::Options&) {
    auto disabled = std::make_shared<ui::Command>([] {});
    disabled->enabled.set(false);
    for (bool withChild : {true, false}) {
        auto items = ui::Items::strings({L"Parent", L"", L"Disabled", L"Grandchild", L"Child", L"Next"});
        items.level = [withChild](std::size_t i) -> std::size_t { return i == 3 ? 2 : (i && i < (withChild ? 5u : 4u) ? 1 : 0); };
        items.expanded = [](std::size_t i) { return i == 0 ? std::optional{true} : std::nullopt; };
        items.separator = [](std::size_t i) { return i == 1; };
        items.command = [&](std::size_t i) { return i == 2 ? disabled : nullptr; };
        ui::List group(L"Folders", items);
        require(group.select(0) && group.navigate({VK_RIGHT, true}) && group.current() == (withChild ? 4 : 0),
            "Right did not stop at the first available child or left the group");
    }
    {
        auto items = ui::Items::strings({L"Parent", L"First child", L"Second child"});
        items.level = [](std::size_t i) { return std::array{0u, 2u, 1u}[i]; };
        items.expanded = [](std::size_t i) { return i == 0 ? std::optional{true} : std::nullopt; };
        ui::List group(L"Folders", items);
        require(group.select(0) && group.navigate({VK_RIGHT, true}) && group.current() == 1,
            "Right skipped the first child when its level skipped a number");
    }
    // Mail holds Inbox and Projects, and Projects holds Website; Projects starts folded.
    const std::vector<std::wstring> names{L"Mail", L"Inbox", L"Projects", L"Website"};
    const std::vector<std::size_t> levels{0, 1, 1, 2};
    bool projectsOpen{};
    const auto rows = [&] {
        auto shown = std::make_shared<std::vector<std::size_t>>(std::vector<std::size_t>{0, 1, 2});
        if (projectsOpen) { shown->push_back(3); }
        ui::Items items{shown->size(), [shown, &names](std::size_t i) { return names[(*shown)[i]]; }};
        items.level = [shown, &levels](std::size_t i) { return levels[(*shown)[i]]; };
        items.expanded = [shown, &projectsOpen](std::size_t i) -> std::optional<bool> {
            const auto node = (*shown)[i];
            if (node == 0) { return true; }
            if (node == 2) { return projectsOpen; }
            return std::nullopt;
        };
        return items;
    };
    auto list = std::make_shared<ui::List>(L"Folders", rows(), 24, 120);
    std::vector<std::pair<std::size_t, bool>> requests;
    auto onExpand = list->on_expand([&](std::size_t row, bool open) {
        requests.emplace_back(row, open);
        if (row != 2) { return; }
        projectsOpen = open;
        list->set_items(rows());
        list->go_to(2);
    });
    ElementTree tree(list);
    tree.set_viewport({200, 120});
    tree.update_layout();
    require(list->accessibility()->controlType == UIA_TreeControlTypeId, "A list with levels was not a tree");
    require(list->request_focus(), "List focus");
    tree.key({VK_DOWN, true});
    tree.key({VK_DOWN, true});
    tree.key({VK_DOWN, true});
    tree.key({VK_RIGHT, true});
    require(requests.size() == 1 && requests[0] == std::pair<std::size_t, bool>{2, true} && list->items().count == 4,
        "Right did not ask to open a folded row");
    tree.key({VK_RIGHT, true});
    require(list->selected() == 3, "Right on an open row did not move to its first child");
    tree.key({VK_LEFT, true});
    require(list->selected() == 2 && requests.size() == 1, "Left on a leaf did not move to its parent");
    tree.key({VK_LEFT, true});
    require(requests.size() == 2 && !requests[1].second && list->items().count == 3, "Left did not ask to fold an open row");
    tree.key({VK_LEFT, true});
    require(list->selected() == 0, "Left on a folded row did not move to its parent");
    tree.update_layout();
    const auto* projects = tree.hit_test({8, 60});
    const auto* inbox = tree.hit_test({8, 30});
    require(projects && projects->accessibility()->controlType == UIA_TreeItemControlTypeId &&
        projects->accessibility()->level == 2 && projects->accessibility()->expansion &&
        !projects->accessibility()->expansion->on && inbox && !inbox->accessibility()->expansion,
        "Tree rows did not expose their level and expansion");
    projects->accessibility()->expansion->set(true);
    require(requests.size() == 3 && requests[2] == std::pair<std::size_t, bool>{2, true},
        "Automation's Expand did not reach the owner");
    list->set_items(ui::Items::strings({L"Plain"}));
    require(list->accessibility()->controlType == UIA_ListControlTypeId, "A list without levels stayed a tree");
    bool replace{};
    auto changing = rows();
    changing.expanded = [&](std::size_t) {
        if (replace) { list->set_items({}); }
        return false;
    };
    list->set_items(changing);
    list->go_to(0);
    tree.update_layout();
    replace = true;
    tree.key({VK_RIGHT, true});
    require(!list->items().count && requests.size() == 3, "Expanded a row from a replaced model");

    replace = false;
    changing.expanded = {};
    changing.level = [&](std::size_t row) {
        if (replace && !row) { list->set_items({}); }
        return row;
    };
    list->set_items(changing);
    list->go_to(1);
    tree.update_layout();
    replace = true;
    tree.key({VK_LEFT, true});
    require(!list->items().count && !list->current(), "Visited a parent after its model changed");
    return 0;
}

int replace(const testing::Options&) {
    const auto numbered = [](std::size_t count) {
        return ui::Items{count, [](std::size_t i) { return L"Row " + std::to_wstring(i); }};
    };
    auto list = std::make_shared<ui::List>(L"Folders", numbered(10), 24, 72);
    int selections{};
    auto onSelection = list->on_selection([&](ui::List::Index) { ++selections; });
    ElementTree tree(list);
    tree.set_viewport({200, 72});
    tree.update_layout();
    require(list->go_to(5), "go_to");
    tree.update_layout();
    require(list->scroll_offset() == 72 && selections == 1, "go_to did not reveal the row");
    list->replace_items(numbered(12), 4);
    tree.update_layout();
    const auto* row = tree.hit_test({8, 30});
    require(list->selected() == 4 && list->current() == 4 && list->scroll_offset() == 72 && selections == 1,
        "Replacing the rows moved the view or raised a selection change");
    require(row && row->accessibility()->selected == true, "The selected row was not exposed as selected");
    tree.pointer({PointerEvent::Kind::move, {8, 30}});
    list->replace_items(numbered(12), 4);
    tree.update_layout();
    const auto* hovered = tree.hit_test({8, 30});
    require(hovered && hovered->hovered(), "A row realized again under a still pointer was not hovered");
    require(list->request_focus(), "List focus");
    tree.key({VK_DOWN, true});
    require(list->selected() == 5, "The keyboard did not go on from the row given");
    list->replace_items(numbered(3), std::nullopt, 2);
    tree.update_layout();
    require(!list->selected() && list->current() == 2 && list->scroll_offset() == 0,
        "Fewer rows did not clamp the view or keep the current row");
    bool rejected{};
    try { list->replace_items(numbered(3), 3); } catch (const std::out_of_range&) { rejected = true; }
    require(rejected && list->items().count == 3, "A selection past the rows was accepted");
    return 0;
}

int content(const testing::Options&) {
    // Even rows carry a button near their right end.
    std::vector<std::wstring> labels;
    for (int i = 0; i < 20; ++i) { labels.push_back(L"Row " + std::to_wstring(i)); }
    int presses{}, made{};
    ui::Items items{labels.size(), [&](std::size_t i) { return labels[i]; }};
    items.content = [&](std::size_t i) -> std::shared_ptr<Element> {
        if (i % 2) { return nullptr; }
        ++made;
        auto content = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::canvas});
        content->set_preferred_size({200, 0});
        auto button = std::make_shared<ui::Button>(L"Sync " + std::to_wstring(i), [&] { ++presses; });
        button->set_preferred_size({40, 22});
        button->set_offset({150, 4});
        content->add(button);
        return content;
    };
    auto list = std::make_shared<ui::List>(L"Folders", items, 30, 90);
    ElementTree tree(list);
    tree.set_viewport({200, 90});
    tree.update_layout();
    require(made == 2, "Content was not made for the realized rows only");
    using Kind = PointerEvent::Kind;
    using Mouse = PointerEvent::Button;
    tree.pointer({Kind::down, {160, 10}, Mouse::left});
    tree.pointer({Kind::up, {160, 10}, Mouse::left});
    require(presses == 1 && !list->selected(), "A row's button did not take the press before the row");
    tree.pointer({Kind::down, {8, 10}, Mouse::left});
    tree.pointer({Kind::up, {8, 10}, Mouse::left});
    require(list->selected() == 0, "A press beside a row's button did not reach the row");
    require(list->index_at({8, 45}) == 1 && !list->index_at({8, -1}) && !list->index_at({8, 95}), "index_at");
    list->set_scroll_offset(30);
    tree.update_layout();
    require(list->index_at({8, 45}) == 2, "index_at did not follow the scroll position");
    labels[2] = L"Row 2, 5 unread";
    list->refresh(2);
    const Element* row = tree.hit_test({8, 40});
    while (row && !(row->accessibility() && row->accessibility()->name.starts_with(L"Row 2"))) { row = row->parent(); }
    require(row && row->accessibility()->name == L"Row 2, 5 unread", "refresh did not read the label again");
    require(row->bounds().width == 200 && list->index_at({191, 40}) == 2, "The default scrollbar overlays its rows");
    list->set_reserve_scrollbar_gutter(true);
    tree.update_layout();
    require(row->bounds().width == 188 && list->row_bounds(2).width == 188 && !list->index_at({188, 40}) &&
        list->index_at({187, 40}) == 2 && list->scroll_offset() == 30, "The scrollbar gutter disagrees with row geometry");
    list->set_scrollbar(false);
    tree.update_layout();
    require(row->bounds().width == 200 && list->index_at({191, 40}) == 2, "A hidden scrollbar kept its gutter");
    list->set_scrollbar(true);
    tree.set_viewport({200, 650});
    tree.update_layout();
    require(list->row_bounds(2).width == 200 && list->index_at({191, 70}) == 2, "Rows that fit kept a gutter");
    tree.set_viewport({200, 90});
    tree.update_layout();
    require(list->row_bounds(2).width == 188 && !list->index_at({191, 70}), "A resize did not restore the gutter");
    return 0;
}

void popup_presentation() {
    auto content = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::canvas});
    auto picker = std::make_shared<ui::Dropdown>(L"Size", ui::Items::strings({L"Small", L"Medium", L"Large"}), 20, 90);
    picker->set_offset({20, 100});
    picker->set_preferred_size({120, 32});
    picker->set_selected(1);
    picker->set_popup_presentation({.minimumRowHeight = 30, .padding = 5, .alignSelection = true});
    content->add(picker);
    ElementTree tree(std::make_shared<ui::PopupHost>(content));
    tree.set_viewport({160, 240});
    tree.update_layout();
    require(picker->open(), "Could not open the framed dropdown");
    const auto& list = picker->popup();
    auto box = list.viewport_bounds();
    require(box.x == 20 && box.y == 71 && box.width == 120 && box.height == 90,
            "The opening selection did not center on the trigger");
    tree.key({VK_DOWN, true});
    tree.update_layout();
    require(list.selected() == 2 && list.viewport_bounds().y == box.y, "Preview moved the popup");
    tree.pointer({PointerEvent::Kind::down, {17, 77}, PointerEvent::Button::left});
    tree.pointer({PointerEvent::Kind::up, {17, 77}, PointerEvent::Button::left});
    require(picker->expanded() && picker->selected() == 1, "Pressing the frame picked a row or dismissed it");
    tree.key({VK_ESCAPE, true});
    picker->set_offset({0, 0});
    tree.update_layout();
    require(picker->open() && list.viewport_bounds().x == 5 && list.viewport_bounds().y == 5,
            "The frame went outside the host");
    picker->close();
    // Space above and below the rows only, on either side of the trigger and in a host that is too small for all of it.
    const auto padded = [&](float y, layout::Rect expected) {
        picker->set_offset({20, y});
        tree.update_layout();
        require(picker->open() && list.viewport_bounds() == expected && list.parent()->viewport_bounds() ==
                    layout::Rect{expected.x, expected.y - 4, expected.width, expected.height + 8},
                "The space above and below the rows is wrong");
        picker->close();
    };
    picker->set_popup_presentation({.verticalPadding = 4});
    padded(100, {20, 136, 120, 60});
    padded(180, {20, 116, 120, 60});
    tree.set_viewport({160, 70});
    padded(0, {20, 36, 120, 30});
    tree.set_viewport({160, 240});
    picker->set_popup_presentation({.padding = 5, .verticalPadding = 3});
    picker->set_offset({20, 100});
    tree.update_layout();
    require(picker->open() && list.viewport_bounds().x == 25 && list.viewport_bounds().y == 140, "The two kinds of space did not add up");
    picker->set_popup_presentation({.minimumRowHeight = 30, .padding = 5, .alignSelection = true, .verticalPadding = 3});
    require(picker->open() && list.viewport_bounds().y == 71, "The space moved the opening selection away from the trigger");
    for (const float wrong : {-1.f, INFINITY}) {
        require(testing::throws<std::invalid_argument>([&] { picker->set_popup_presentation({.verticalPadding = wrong}); }),
                "A popup accepted an impossible space");
    }
    (void)tree.take_dirty_bounds();
    const auto around = list.parent()->viewport_bounds();
    picker->set_popup_tokens(ui::StyleTokens{.background = 0x102030});
    require(tree.take_dirty_bounds() == around, "New colors left the space around the rows as it was");
    picker->close();
    picker->set_popup_presentation({.minimumRowHeight = 30, .padding = 5, .alignSelection = true});
    picker->set_items({1000, [](std::size_t i) { return std::to_wstring(i); }});
    picker->set_selected(500);
    require(picker->open() && list.scroll_offset() == 499 * 30, "A distant selection did not open in view");
    picker->close();
    auto items = ui::Items::strings({L"Small", L"", L"Large"});
    items.separator = [](std::size_t i) { return i == 1; };
    picker->set_items(items);
    picker->set_popup_presentation({});
    require(picker->open() && list.viewport_bounds().height == 40 + ui::List::separatorHeight,
            "Restoring the default height resized a separator");
    picker->close();
    items.height = [](std::size_t) { return 14.f; };
    picker->set_items(items);
    picker->set_popup_presentation({.minimumRowHeight = 30});
    require(picker->open() && list.viewport_bounds().height == 42, "The theme overrode application row heights");
    picker->close();

    auto six = ui::Items::strings({L"One", L"Two", L"Three", L"Four", L"Five", L"Six"});
    for (auto limit : {std::optional<float>{}, std::optional<float>{192}}) {
        auto field = std::make_shared<ui::Dropdown>(L"Number", six, 32, limit);
        field->set_preferred_size({120, 32});
        field->set_offset({20, 100});
        field->set_popup_presentation({.minimumRowHeight = 37, .padding = 5, .alignSelection = true});
        field->set_selected(2);
        content->add(field);
        tree.update_layout();
        require(field->open() && field->popup().viewport_bounds().height == limit.value_or(222),
                "A taller default row broke the default capacity or overrode an explicit height");
        tree.key({VK_DOWN, true});
        field->set_popup_presentation({});
        require(!field->expanded() && field->selected() == 2, "Changing the frame kept or committed a preview");
        content->remove(*field);
    }
}

int popup(const testing::Options&) {
    popup_presentation();
    auto content = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
    auto dropdown = std::make_shared<ui::Dropdown>(L"Output", ui::Items::strings({L"Stereo", L"Mono", L"Surround"}), 20, 60);
    dropdown->set_selected(0);
    int actions{};
    auto action = std::make_shared<ui::Command>([&] { ++actions; });
    auto unavailable = std::make_shared<ui::Command>([] {});
    unavailable->enabled.set(false);
    auto menuItems = ui::Items::strings({L"Unavailable", L"Apply"});
    menuItems.command = [&](std::size_t i) { return i ? action : unavailable; };
    auto menu = std::make_shared<ui::Menu>(L"Actions", menuItems, 20, 60);
    content->add(dropdown); content->add(menu);
    auto host = std::make_shared<ui::PopupHost>(content);
    ElementTree tree(host);
    tree.set_viewport({180, 160});
    require(dropdown->open(), "Dropdown did not open");
    tree.update_layout();
    auto b = dropdown->popup().viewport_bounds();
    require(b.y == 32 && b.height == 60 && dropdown->focused(), "Popup placement or focus");
    tree.key({VK_DOWN, true}); tree.key({VK_ESCAPE, true});
    require(!dropdown->expanded() && dropdown->selected() == 0, "Escape committed a preview");
    tree.text_input(L"z");
    require(dropdown->selected() == 0, "An unmatched search committed the cancelled preview");
    for (auto key : {KeyEvent{VK_F4, true}, KeyEvent{VK_DOWN, true, false, false, true},
                     KeyEvent{VK_UP, true, false, false, true}}) {
        for (bool open : {false, true}) {
            require(!tree.key({VK_F4, true, false, false, true}) && !tree.key({VK_F4, true, false, true}) &&
                !tree.key({VK_F4, true, true}) && dropdown->expanded() == open, "Picker intercepted a modified F4");
            key.keyData = 0;
            require(tree.key(key) && dropdown->expanded() != open, "Picker did not toggle");
            key.keyData = 1L << 30;
            require(tree.key(key) && dropdown->expanded() != open, "A repeated key toggled the picker again");
        }
    }
    // Holding Space while opening with Down must not arm the trigger again after dismissal.
    for (auto finish : {0, VK_ESCAPE, VK_RETURN}) {
        tree.key({VK_SPACE, true});
        require(dropdown->state().pressed && tree.key({VK_DOWN, true}) && dropdown->expanded(), "Could not open while holding Space");
        if (finish == VK_RETURN) { tree.key({VK_DOWN, true}); }
        if (finish) { tree.key({unsigned(finish), true}); }
        tree.key({VK_SPACE, true, false, false, false, 1L << 30});
        tree.key({VK_SPACE, false});
        require(!dropdown->state().pressed && dropdown->expanded() == !finish &&
            dropdown->selected() == (finish == VK_RETURN ? 1u : 0u), "Held Space disturbed the picker");
        dropdown->close();
    }
    dropdown->set_selected(0);
    tree.key({VK_F4, true}); tree.text_input(L"su");
    require(dropdown->popup().selected() == 2 && dropdown->selected() == 0, "Typing committed a preview");
    for (auto key : {VK_SPACE, VK_RETURN}) {
        for (bool alt : {false, true}) {
            require(!tree.key({unsigned(key), true, false, !alt, alt}) && dropdown->expanded() &&
                dropdown->popup().selected() == 2 && dropdown->selected() == 0, "A modified key committed a preview");
        }
        require(tree.key({unsigned(key), true, false, false, false, 1L << 30}) &&
            tree.key({unsigned(key), false}) && dropdown->expanded(), "A repeat or release committed a preview");
    }
    tree.key({VK_ESCAPE, true}); tree.text_input(L"s");
    require(dropdown->selected() == 2, "A cancelled search changed the next dropdown search");
    dropdown->set_selected(0);
    tree.key({VK_F4, true}); tree.key({VK_DOWN, true}); tree.key({VK_RETURN, true});
    require(!dropdown->expanded() && dropdown->selected_text() == L"Mono", "Keyboard dropdown commit");
    tree.text_input(L"s"); tree.text_input(L"u");
    require(dropdown->selected_text() == L"Surround", "Incremental dropdown search");
    dropdown->open();
    tree.pointer({PointerEvent::Kind::down, {4, 148}, PointerEvent::Button::left});
    require(!dropdown->expanded(), "Outside click left popup open");
    dropdown->open(); menu->request_focus();
    require(!dropdown->expanded() && menu->open(), "Moving focus left two popups open");
    tree.key({VK_RETURN, true});
    require(actions == 1 && !menu->expanded() && menu->selected() == 1, "Menu command or disabled entry");
    dropdown->set_offset({0, 100});
    require(dropdown->open() && dropdown->popup().viewport_bounds().y == 40, "Dropdown did not fit above its trigger");
    require(tree.key({VK_UP, true}) && dropdown->popup().selected() == 1 && dropdown->selected() == 2,
        "Moving up did not preview Mono while keeping Surround");
    dropdown->set_offset({});
    tree.set_viewport({180, 32});
    tree.update_layout();
    require(!dropdown->expanded() && dropdown->selected_text() == L"Surround", "A popup without room stayed open or committed a preview");
    tree.set_viewport({180, 160});
    require(dropdown->open(), "Dropdown did not reopen after the viewport grew");
    content->remove(*dropdown);
    tree.update_layout();
    require(host->children().size() == 1 && !dropdown->expanded(), "Detached trigger left a popup");
    return 0;
}

void selection_inputs(ui::ListSelection mode) {
    ui::Items items{1000, [](std::size_t i) { return std::to_wstring(i); }};
    auto list = std::make_shared<ui::List>(L"Rows", items, 20, 60, ui::ListRole::list, mode);
    ElementTree tree(list);
    tree.set_viewport({120, 60});
    tree.update_layout();
    require(list->request_focus(), "List focus");
    int changes{};
    auto watch = list->on_selection([&](ui::List::Index row) {
        ++changes;
        require(row == list->selected(), "Inconsistent selection change");
        if (row) {
            require(list->current() == row && list->selection_anchor() == row && list->selected_rows().size() == 1,
                "Selection notified before keyboard position or anchor changed");
        }
        for (std::size_t i = 0; i < 3; ++i) {
            auto* item = tree.hit_test({8, 10.f + 20.f * static_cast<float>(i)});
            require(item && item->accessibility()->selected == (i == row), "Selection notified before rows updated");
        }
    });
    tree.pointer({PointerEvent::Kind::down, {8, 50}, PointerEvent::Button::left});
    tree.pointer({PointerEvent::Kind::up, {8, 50}, PointerEvent::Button::left});
    require(list->selected() == 2 && changes == 1, "Pointer selection");
    tree.key({VK_UP, true});
    require(list->selected() == 1 && changes == 2, "Keyboard selection");
    auto* third = tree.hit_test({8, 50});
    require(third && third->select_item(SelectionAction::select) && list->selected() == 2 && changes == 3,
        "Automation selection");
    require(third->select_item(SelectionAction::select) && changes == 3, "Duplicate selection notified twice");
    if (mode == ui::ListSelection::single) {
        require(!list->select(1, SelectionAction::add) && list->selected() == 2 && list->current() == 2 && changes == 3,
            "Single selection accepted a second item");
    }
    require(third->select_item(SelectionAction::remove) && !list->selected() && changes == 4,
        "Automation failed to clear the selection");
    require(list->select(999) && list->selected() == 999 && changes == 5, "Offscreen selection");
    require(third->select_item(SelectionAction::select) && list->selected() == 2 && changes == 6,
        "Automation left an offscreen row selected");
}

// Code fills in a list that does not show. The user cannot reach it.
void hidden_selection(ui::ListSelection mode) {
    auto root = std::make_shared<Element>();
    int hide{};     // A callback of the model hides the list at this many calls from now.
    const auto call = [&] { if (hide && !--hide) { root->set_collapsed(true); } };
    ui::Items items{20, [&](std::size_t i) { call(); return std::to_wstring(i); }};
    items.selectable = [&](std::size_t i) { call(); return i != 3 && i != 19; };
    items.command = [&](std::size_t) { call(); return std::shared_ptr<ui::Command>{}; };
    auto list = std::make_shared<ui::List>(L"Rows", std::move(items), 20, 80, ui::ListRole::list, mode);
    root->add(list);
    ElementTree tree(root);
    tree.set_viewport({120, 80});
    list->select(0);
    int changes{}, hidden{};
    auto watch = list->on_selection([&](auto) { ++changes; hidden += root->collapsed(); });
    root->set_collapsed(true);
    require(list->select(1) && list->selected() == 1 && changes == 1 && !list->request_focus() && !list->go_to(2) && !list->go_to(3) && list->current() == 1,
        "A hidden list refused a choice from code, or moved as for a key");
    require(!list->select(3) && list->selected() == 1, "A hidden list chose a row that cannot be selected");
    if (mode == ui::ListSelection::multiple) {
        require(list->select(2, SelectionAction::add) && list->select(1, SelectionAction::remove) && list->selected() == 2, "A hidden list did not add or remove");
        list->select(1);
    }
    root->set_enabled(false);
    require(!list->select(0) && list->selected() == 1, "A disabled and hidden list changed selection");
    root->set_enabled(true);
    root->set_collapsed(false);
    tree.update_layout();
    require(list->request_focus() && tree.key({VK_DOWN, true}) && list->selected() == 2, "The arrows did not start at the choice that was made while hidden");
    // Whichever callback of the model hides the list, a key at work no longer chooses in it.
    std::vector<KeyEvent> keys{{.key = VK_UP, .down = true}, {.key = VK_NEXT, .down = true}, {.key = VK_END, .down = true}};
    if (mode == ui::ListSelection::multiple) {
        keys.insert(keys.end(), {{.key = VK_UP, .down = true, .shift = true}, {.key = VK_UP, .down = true, .control = true}, {.key = 'A', .down = true, .control = true},
            {.key = VK_SPACE, .down = true, .control = true}});
    }
    for (const auto& key : keys) {
        int calls{};
        do {
            hide = 0;
            root->set_collapsed(false);
            tree.update_layout();
            list->select(2);
            list->set_scroll_offset(0);
            tree.update_layout();
            require(list->request_focus() && list->current() == 2, "The list did not come back");
            hidden = changes = 0;
            hide = ++calls;
            tree.key(key);
            require(!hidden, "A key chose in a list that had just been hidden");
            require(!root->collapsed() || changes || list->current() == 2, "A key moved in a list that had just been hidden");
        } while (root->collapsed());
        require(calls > 1, "The key asked the model nothing");
    }
}

void required_selection(ui::ListSelection mode) {
    auto items = ui::Items::strings({L"General", L"Reading", L"Accounts"});
    auto list = std::make_shared<ui::List>(L"Sections", items, 20, 40, ui::ListRole::list, mode);
    ElementTree tree(list);
    tree.set_viewport({120, 40});
    list->select(1);
    auto state = *list->accessibility();
    state.selection->required = true;
    list->set_accessibility(std::move(state));
    auto* reading = tree.hit_test({8, 30});
    int changes{};
    auto watch = list->on_selection([&](ui::List::Index) { ++changes; });
    require(reading && !reading->select_item(SelectionAction::remove) && !list->select(1, SelectionAction::remove) &&
        !list->select(std::nullopt), "Cleared the last required selection");
    require(list->selected() == 1 && list->current() == 1 && list->selection_anchor() == 1 &&
        reading->accessibility()->selected == true && changes == 0, "Rejected clear disturbed the selected section");
    require(list->select(0) && list->selected() == 0 && changes == 1, "Could not switch required selection");
    list->set_items(items);
    auto* general = tree.hit_test({8, 10});
    require(!list->selected() && !list->current() && general && general->accessibility()->selected == false &&
        changes == 2, "A model reset invented a required selection");
    require(list->select(0) && changes == 3, "Could not select after a model reset");
    if (mode == ui::ListSelection::multiple) {
        list->replace_items(items, 2, 0);
        auto* first = tree.hit_test({8, 10});
        require(first && first->accessibility()->selected == false && list->selected() == 2 &&
            !list->select(2, SelectionAction::remove) && list->current() == 0 && changes == 3,
            "An offscreen required selection was replaced by a visible row");
        require(list->select(0, SelectionAction::add) && list->select(2, SelectionAction::remove) &&
            list->selected() == 0 && changes == 5, "Removing one of two required selections failed");
    }
}

void refresh_reentry() {
    for (int stop = 0; stop < 4; ++stop) {
        for (bool release : {false, true}) {
            auto list = std::make_shared<ui::List>(L"Rows", ui::Items{});
            int reads{};
            bool refreshing{};
            const auto read = [&] {
                if (!refreshing || reads++ != stop) { return; }
                if (release) { list.reset(); }
                else { list->set_items({}); }
            };
            ui::Items items{1, [&](std::size_t) { read(); return L"One"; }};
            items.expanded = [&](std::size_t) { read(); return true; };
            items.accelerator = [&](std::size_t) { read(); return L"Ctrl+R"; };
            items.checked = [&](std::size_t) { read(); return true; };
            list->replace_items(std::move(items), 0);
            refreshing = true;
            list->refresh(0);
            require(reads == stop + 1 && (release ? !list : list->items().count == 0),
                "Refresh continued reading a discarded row");
        }
    }
}

void selection_reentry() {
    auto list = std::make_shared<ui::List>(L"Rows", ui::Items{});
    auto items = ui::Items::strings({L"One", L"Two"});
    items.selectable = [&](std::size_t) {
        list->set_items({});
        return true;
    };
    list->set_items(items);
    require(!list->select(1) && !list->items().count && !list->selected(), "Selected a replaced row");
    items.selectable = {};
    items.command = [&](std::size_t) {
        list->set_items({});
        return std::shared_ptr<ui::Command>{};
    };
    list->set_items(items);
    require(!list->go_to(1) && !list->items().count && !list->current(), "Navigated to a replaced row");
    bool replace{}, ran{};
    auto command = std::make_shared<ui::Command>([&] { ran = true; });
    items.command = [&](std::size_t) {
        if (replace) { list->set_items({}); }
        return command;
    };
    list->set_items(items);
    list->select(1);
    replace = true;
    require(!list->activate_selected() && !ran && !list->items().count, "Activated a row replaced by its command lookup");
    list->set_items(ui::Items::strings({L"One", L"Two"}));
    auto watch = list->on_selection([&](ui::List::Index) { list.reset(); });
    require(list->go_to(1) && !list, "A selection listener could not release its list");
    for (bool indexed : {false, true}) {
        auto source = ui::Items::strings({L"One", L"Two"});
        if (indexed) { source.findPrefix = [](std::wstring_view, std::size_t) { return ui::List::Index{1}; }; }
        list = std::make_shared<ui::List>(L"Rows", source);
        watch = list->on_selection([&](ui::List::Index) { list.reset(); });
        require(list->type_ahead(L"t") && !list, "Type-ahead reused a released list");
    }
}

void removal_reentry() {
    struct Preview : Element {
        std::function<void()> leave;
        void on_hover_changed(bool inside) override { if (!inside) { leave(); } }
    };
    auto list = std::make_shared<ui::List>(L"Rows", ui::Items{}, 20);
    ElementTree tree(list);
    tree.set_viewport({120, 20});
    auto items = ui::Items::strings({L"One", L"Two"});
    bool rejected{};
    items.content = [&](std::size_t) {
        auto preview = std::make_shared<Preview>();
        preview->leave = [&] { rejected = testing::throws<std::logic_error>([&] { list->set_items({}); }); };
        return preview;
    };
    list->set_items(items);
    tree.pointer({PointerEvent::Kind::move, {8, 10}});
    list->set_scroll_offset(20);
    tree.update_layout();
    require(rejected && list->visible_rows().first == 1, "A leave handler replaced a model during row recycling");
    rejected = false;
    list->set_items(ui::Items::strings({L"New"}));
    tree.update_layout();
    require(rejected && list->items().label(0) == L"New" && list->select(0),
        "A nested replacement interrupted the outer model change");

    struct Release : Element {
        explicit Release(std::shared_ptr<ui::List>& list) : owner(list) {}
        ~Release() override { owner.reset(); }
        std::shared_ptr<ui::List>& owner;
    };
    auto detached = std::make_shared<ui::List>(L"Rows", ui::Items{});
    items.content = [&](std::size_t) { return std::make_shared<Release>(detached); };
    detached->set_items(items);
    require(detached->select(0), "Did not realize the selected row");
    detached->set_items({});
    require(!detached, "Row destruction failed to release its list");
}

void additive_ranges() {
    auto disabled = std::make_shared<ui::Command>([] {});
    disabled->enabled.set(false);
    ui::Items rows{10, [](std::size_t i) { return std::to_wstring(i); }};
    rows.selectable = [](std::size_t i) { return i != 3; };
    rows.separator = [](std::size_t i) { return i == 4; };
    rows.command = [&](std::size_t i) { return i == 5 ? disabled : nullptr; };
    auto list = std::make_shared<ui::List>(L"Rows", ui::Items{}, 20, 120, ui::ListRole::list, ui::ListSelection::multiple);
    list->replace_items(rows, {0, 1, 6, 9}, 8, 1);
    list->animate_rows({6, 8}, false, std::chrono::milliseconds{0}, {});
    require(list->navigate({VK_SPACE, true, true, true}) &&
        std::ranges::equal(list->selected_rows(), std::array{0u, 1u, 2u, 6u, 8u, 9u}) &&
        list->current() == 8 && list->selection_anchor() == 1,
        "Ctrl+Shift lost an existing selection or added an unavailable row");
    require(list->navigate({VK_SPACE, true, true}) &&
        std::ranges::equal(list->selected_rows(), std::array{1u, 2u, 8u}),
        "Shift retained rows outside the range or selected a closing row");

    for (bool command : {false, true}) {
        bool replaced{};
        const auto read = [&](std::size_t i, bool commandLookup) {
            require(!replaced, "A range query continued reading the old model");
            if (i == 2 && commandLookup == command) {
                replaced = true;
                list->replace_items(ui::Items::strings({L"W", L"X", L"Y", L"Z"}), 0);
            }
        };
        auto source = ui::Items::strings({L"A", L"B", L"C", L"D"});
        source.command = [&](std::size_t i) { read(i, true); return std::shared_ptr<ui::Command>{}; };
        source.selectable = [&](std::size_t i) { read(i, false); return true; };
        list->replace_items(std::move(source), 1);
        auto watch = list->on_selection([](ui::List::Index) { require(false, "A discarded range raised selection"); });
        list->navigate({VK_END, true, true, true});
        require(replaced && list->selected() == 0 && list->selected_rows().size() == 1 &&
            list->current() == 0 && list->selection_anchor() == 0, "A range replaced the new model's selection");
    }
}

int multiselect(const testing::Options&) {
    refresh_reentry();
    required_selection(ui::ListSelection::single);
    required_selection(ui::ListSelection::multiple);
    hidden_selection(ui::ListSelection::single);
    hidden_selection(ui::ListSelection::multiple);
    removal_reentry();
    selection_reentry();
    additive_ranges();
    selection_inputs(ui::ListSelection::single);
    selection_inputs(ui::ListSelection::multiple);
    unsigned labels{};
    ui::Items data{1000000, [&](std::size_t i) { ++labels; return std::to_wstring(i); }};
    data.selectable = [](std::size_t i) { return i != 2; };
    data.separator = [](std::size_t i) { return i == 3; };
    auto disabled = std::make_shared<ui::Command>([] {});
    disabled->enabled.set(false);
    data.command = [&](std::size_t i) { return i == 4 ? disabled : nullptr; };
    auto list = std::make_shared<ui::List>(L"Rows", data, 20, 120, ui::ListRole::list, ui::ListSelection::multiple);
    ElementTree tree(list);
    tree.set_viewport({100, 120});
    tree.update_layout();
    const auto click = [&](float y, unsigned keys) {
        PointerEvent e{PointerEvent::Kind::down, {8, y}, PointerEvent::Button::left};
        e.modifiers = keys;
        tree.pointer(e);
        e.kind = PointerEvent::Kind::up;
        tree.pointer(e);
    };
    using Rows = std::initializer_list<std::size_t>;
    const auto selected = [&](Rows rows) { return std::ranges::equal(list->selected_rows(), rows); };
    unsigned changes{};
    auto watch = list->on_selection([&](ui::List::Index first) {
        ++changes; require(first == list->selected(), "Stale selection notification");
    });
    click(10, 0); click(30, MK_CONTROL);
    require(selected({0, 1}) && list->current() == 1 && changes == 2, "Ctrl-click did not add an item");
    click(97, MK_SHIFT);
    require(selected({1, 5}) && list->current() == 5, "Shift-click included unavailable rows or lost its anchor");
    tree.key({VK_DOWN, true, true});
    require(selected({1, 5, 6}), "Shift+Down failed to extend from the original anchor");
    tree.key({VK_UP, true, true});
    require(selected({1, 5}), "Reversing the range left the old end selected");
    tree.key({VK_END, true, false, true});
    require(selected({1, 5}) && list->current() == 999999, "Ctrl+End changed selection");
    tree.key({VK_SPACE, true, false, true});
    require(selected({1, 5, 999999}), "Ctrl+Space did not add the keyboard row");
    tree.key({VK_SPACE, true, false, true});
    require(selected({1, 5}), "Ctrl+Space did not remove the keyboard row");
    tree.key({'A', true, false, true});
    tree.update_layout();
    require(list->selected_rows().size() == 999997 && list->selected() == 0 &&
        list->realized_count() <= 8 && labels < 30, "Select all realized the model or included unavailable rows");
    const auto prior = changes;
    tree.key({'A', true, false, true});
    require(changes == prior, "Unchanged selection was announced twice");
    require(list->select(999999, SelectionAction::remove) && list->selected_rows().back() == 999998 &&
            !list->select(4, SelectionAction::add), "Programmatic selection bypassed the model");
    list->set_items({});
    require(selected({}) && !list->current() && changes == prior + 2, "Model replacement retained old selection");
    list->replace_items(data, {7, 5, 7}, 8, 5);
    require(selected({5, 7}) && list->current() == 8 && list->selection_anchor() == 5 &&
        changes == prior + 2 && list->realized_count() == 1, "Restore realized the selection or announced a user change");
    list->navigate({VK_DOWN, true, true});
    require(selected({5, 6, 7, 8, 9}), "Shift navigation lost its restored anchor");
    return 0;
}

// At 36 million DIPs a float cannot tell the last two DIPs of a row from the next row.
// Check the actual pointer route as well as the list's lookup and the row's painted bounds.
void deep_scroll() {
    using Kind = PointerEvent::Kind;
    using Mouse = PointerEvent::Button;
    ui::Items items{1'000'000, [](std::size_t i) { return std::to_wstring(i); }};
    auto list = std::make_shared<ui::List>(L"Rows", items, 72, 720);
    ElementTree tree(list);
    tree.set_viewport({380, 720});
    tree.update_layout();
    const auto check = [&](float y, std::size_t index) {
        auto* row = tree.hit_test({8, y});
        require(row && row->accessibility() && row->accessibility()->name == std::to_wstring(index) &&
            list->index_at({8, y}) == index, "A deep pointer hit the wrong row");
        return row;
    };
    int changes{};
    auto redirect = list->on_visible_rows_changed([&](ui::List::RowRange range) {
        if (range.first == 400000) { list->set_scroll_offset(36'000'000); }
    });
    auto watch = list->on_scroll([&](const auto& position) {
        ++changes;
        require(position.offset == list->scroll_offset() && list->visible_rows().first == 500000,
            "Reported a scroll before the visible rows settled");
        check(70, 500000);
    });
    list->set_scroll_offset(28'800'000);
    tree.update_layout();
    redirect.disconnect();
    check(71.75f, 500000);
    check(72, 500001);
    tree.pointer({Kind::down, {8, 70}, Mouse::left});
    tree.pointer({Kind::up, {8, 70}, Mouse::left});
    require(list->selected() == 500000, "A press chose the next row");
    require(tree.pointer({Kind::wheel, {8, 40}, {}, -1.f / 32}), "Dropped a small wheel delta");
    tree.update_layout();
    require(changes == 2 && list->scroll_offset() == 36'000'001.5 &&
        check(70.5f, 500001)->viewport_bounds().y == 70.5f, "Rounded a deep scroll");
    watch.disconnect();

    // Wheel input over a row whose command is disabled still scrolls the list.
    {
        auto disabled = std::make_shared<ui::Command>([] {});
        disabled->enabled.set(false);
        ui::Items wheelItems{20, [](std::size_t i) { return std::to_wstring(i); }};
        wheelItems.command = [&](std::size_t i) { return i == 0 ? disabled : nullptr; };
        auto wheelList = std::make_shared<ui::List>(L"Disabled rows", std::move(wheelItems), 24, 96);
        auto host = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        host->add(wheelList);
        ElementTree wheelTree(host);
        wheelTree.set_viewport({120, 96});
        wheelTree.update_layout();
        require(wheelTree.pointer({Kind::wheel, {20, 12}, {}, -1}) && wheelList->scroll_offset() > 0,
            "Wheel over a list row with a disabled command did not scroll the list");
    }

    // Cross a block boundary in both directions while the row under the pointer stays live.
    list->set_scroll_offset(8191);
    tree.update_layout();
    auto* crossing = check(24, 114);
    list->set_scroll_offset(8209.5);
    tree.update_layout();
    require(check(0, 114) == crossing && crossing->viewport_bounds().y == -1.5f, "Rebasing replaced or moved a row");
    list->set_scroll_offset(8191);
    tree.update_layout();
    require(check(17, 114) == crossing && crossing->viewport_bounds().y == 17, "Scrolling back lost the row");

    // The last page can start between whole DIPs.
    float firstHeight = 40;
    items.height = [&](std::size_t i) { return i == 0 ? firstHeight : i % 2 ? 33.5f : 40.f; };
    list->set_items(items);
    tree.set_viewport({380, 100.25f});
    tree.update_layout();
    list->reveal(999999);
    tree.update_layout();
    require(list->scroll_offset() == 36'749'899.75 && list->scroll_offset() == list->scroll_limit() &&
        check(66.75f, 999999)->viewport_bounds().y == 66.75f, "Rounded the bottom of a long list");
    check(66.5f, 999998);
    firstHeight += 0.5f;
    require(list->refresh_heights({0, 1}), "Missed a change above the last page");
    tree.update_layout();
    require(list->scroll_offset() == 36'749'900.25 && check(66.75f, 999999)->viewport_bounds().y == 66.75f,
        "Refreshing a height lost the fractional inset");
    list->animate_rows({999998, 999999}, false, std::chrono::milliseconds{0}, {});
    tree.update_layout();
    require(list->scroll_limit() == 36'749'860.25 && check(66.75f, 999999)->viewport_bounds().y == 66.75f,
        "Closing rows rounded the last page");
}

void reveal_row_content() {
    ui::Items items{1'000'000, [](std::size_t i) { return std::to_wstring(i); }};
    auto button = std::make_shared<ui::Button>(L"Open", [] {});
    items.content = [&](std::size_t i) { return i == 1 ? button : nullptr; };
    auto list = std::make_shared<ui::List>(L"Rows", items, 40, 120);
    ElementTree tree(list);
    tree.set_viewport({200, 120});
    list->select(1);
    list->set_scroll_offset(50);
    tree.update_layout();
    require(button->request_focus() && list->scroll_offset() == 40, "Focus left the top of a row clipped");
    list->set_scroll_offset(36'000'000);
    tree.update_layout();
    require(button->focused(), "Moving a retained row above the canvas cleared focus");
    require(list->request_focus() && tree.move_focus(), "Tab could not reach the retained row");
    tree.update_layout();
    require(button->focused() && list->scroll_offset() == 40 && tree.hit_test({8, 1}) == button.get(),
        "Tab did not reveal the focused row");

    list->set_layout({.kind = ElementLayout::Kind::scroll, .padding = {.left = 24}});
    tree.set_viewport({40, 120});
    tree.update_layout();
    require(list->request_focus() && button->request_focus(), "Leading padding blocked focus inside a narrow virtual row");

    // Clicking inside a tall RadioGroup or List in a ScrollView must not jump the scroll view,
    // and arrow keys in a RadioGroup must scroll the chosen option into view.
    {
        std::vector<std::wstring> labels;
        for (int i = 0; i < 20; ++i) { labels.push_back(L"Option " + std::to_wstring(i)); }
        auto group = std::make_shared<ui::RadioGroup>(L"Options", labels, 0);
        auto view = std::make_shared<ui::ScrollView>(L"View", layout::Axis::vertical, 100.f);
        view->set_content(group);
        ElementTree radioTree(view);
        radioTree.set_viewport({200, 100});
        radioTree.update_layout();
        const float optHeight = group->option(0).bounds().height;
        view->set_scroll_offset(300);
        radioTree.update_layout();
        const auto expected = static_cast<std::size_t>((300.f + 50.f) / optHeight);
        radioTree.pointer({PointerEvent::Kind::move, {40, 50}});
        radioTree.pointer({PointerEvent::Kind::down, {40, 50}, PointerEvent::Button::left});
        radioTree.update_layout();
        radioTree.pointer({PointerEvent::Kind::up, {40, 50}, PointerEvent::Button::left});
        radioTree.update_layout();
        require(group->selected() == expected && view->scroll_offset() == 300,
            "Clicking an option inside a tall RadioGroup jumped the ScrollView or lost the click");

        view->set_scroll_offset(0);
        group->select(0);
        radioTree.update_layout();
        require(radioTree.focus(group.get()), "Focus tall RadioGroup");
        for (int i = 0; i < 10; ++i) {
            require(radioTree.key({VK_DOWN, true}), "RadioGroup Down key");
            radioTree.update_layout();
        }
        const auto chosenBox = group->option(10).viewport_bounds(true);
        require(group->selected() == 10 && view->scroll_offset() > 0 && chosenBox.height == optHeight,
            "RadioGroup arrow keys moved selection out of sight");

        // If on_selection moves focus to another control farther down the same ScrollView,
        // RadioGroup must not scroll back to the radio option.
        auto page = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto group2 = std::make_shared<ui::RadioGroup>(L"Options2", labels, 0);
        auto tailBtn = std::make_shared<ui::Button>(L"Tail", [] {});
        tailBtn->set_preferred_size({80, 32});
        page->add(group2);
        page->add(tailBtn);
        auto view2 = std::make_shared<ui::ScrollView>(L"View2", layout::Axis::vertical, 100.f);
        view2->set_content(page);
        ElementTree radioRedirectTree(view2);
        radioRedirectTree.set_viewport({200, 100});
        radioRedirectTree.update_layout();
        auto moveFocus = group2->on_selection([&](std::size_t) { (void)tailBtn->request_focus(); });
        require(radioRedirectTree.focus(group2.get()), "Focus group2");
        require(radioRedirectTree.key({VK_DOWN, true}), "Down on group2");
        radioRedirectTree.update_layout();
        require(tailBtn->focused() && tailBtn->viewport_bounds(true).height == 32 && view2->scroll_offset() > 400,
            "RadioGroup::on_key scrolled back over a control focused by on_selection");
    }
    {
        auto tallList = std::make_shared<ui::List>(L"Rows", ui::Items{12, [](std::size_t i) { return std::to_wstring(i); }}, 32.f, 384.f);
        auto view = std::make_shared<ui::ScrollView>(L"Page", layout::Axis::vertical, 150.f);
        auto page = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto heading = std::make_shared<Element>();
        heading->set_preferred_size({96, 40});
        page->add(heading);
        page->add(tallList);
        view->set_content(page);
        ElementTree pageTree(view);
        pageTree.set_viewport({200, 150});
        pageTree.update_layout();
        view->set_scroll_offset(200);
        pageTree.update_layout();
        pageTree.pointer({PointerEvent::Kind::move, {40, 75}});
        pageTree.pointer({PointerEvent::Kind::down, {40, 75}, PointerEvent::Button::left});
        pageTree.update_layout();
        pageTree.pointer({PointerEvent::Kind::up, {40, 75}, PointerEvent::Button::left});
        pageTree.update_layout();
        require(tallList->selected() == 7 && view->scroll_offset() == 200,
            "Clicking a row in a tall List inside a ScrollView jumped or lost the click");
        view->set_scroll_offset(0);
        pageTree.update_layout();
        pageTree.pointer({PointerEvent::Kind::move, {40, 75}});
        pageTree.pointer({PointerEvent::Kind::down, {40, 75}, PointerEvent::Button::left});
        pageTree.update_layout();
        pageTree.pointer({PointerEvent::Kind::up, {40, 75}, PointerEvent::Button::left});
        pageTree.update_layout();
        require(tallList->selected() == 1 && view->scroll_offset() == 0,
            "Clicking a row in a tall List at offset 0 jumped or lost the click");
    }

    // Focus inside Items::content survives wheel scrolling (even on an unselected, non-current row)
    // and transfers cleanly on List arrow navigation, tree keys, Ctrl+A, and type-ahead.
    for (const bool listFocusable : {true, false}) {
        std::vector<std::shared_ptr<ui::Button>> rowButtons(200);
        int buttonClicks{};
        ui::Items rowItems{200, [](std::size_t i) { return i == 150 ? std::wstring{L"New York"} : L"Row " + std::to_wstring(i); }};
        rowItems.content = [&](std::size_t i) -> std::shared_ptr<Element> {
            auto b = std::make_shared<ui::Button>(L"B" + std::to_wstring(i), [&] { ++buttonClicks; });
            b->set_preferred_size({40, 20});
            b->set_align(layout::Align::start);
            rowButtons[i] = b;
            return b;
        };
        auto rowList = std::make_shared<ui::List>(L"List", rowItems, 32.f, 160.f);
        rowList->set_focusable(listFocusable);
        ElementTree rowTree(rowList);
        rowTree.set_viewport({200, 160});
        rowTree.update_layout();
        // Select row 1 so row 0 is neither selected nor current before scrolling row 0 offscreen.
        rowList->select(1);
        rowTree.update_layout();
        require(rowTree.focus(rowButtons[0].get()) && rowButtons[0]->focused(), "Focus unselected row 0 button");

        // Wheel row 0 well offscreen: focus must survive in the button.
        rowList->set_scroll_offset(640);
        rowTree.update_layout();
        require(rowButtons[0]->focused() && rowList->contains_focus(),
            "Scrolling an unselected row with focused content offscreen discarded its focus");

        // Arrow navigation continues without dropping keys; focusable list claims focus for itself.
        rowList->set_scroll_offset(0);
        rowList->select(0);
        rowTree.update_layout();
        require(rowTree.focus(rowButtons[0].get()) && rowButtons[0]->focused(), "Re-focus row 0 button");
        int handled{};
        for (int i = 0; i < 12; ++i) {
            handled += rowTree.key({VK_DOWN, true});
            rowTree.update_layout();
        }
        require(handled == 12 && rowList->current() == 12 && rowTree.focused() != nullptr &&
            rowList->focused() == listFocusable,
            "Arrow navigation from focused row content dropped keys or focus");

        // Type-ahead from a row's button also transfers focus to a focusable list so Space and Enter
        // do not click the now-offscreen button in row 0.
        if (listFocusable) {
            for (const bool withFinder : {false, true}) {
                auto taItems = rowItems;
                if (withFinder) {
                    taItems.findPrefix = [](std::wstring_view q, std::size_t) -> ui::List::Index {
                        if (q.starts_with(L"new")) { return 150; }
                        return {};
                    };
                }
                rowList->set_items(taItems);
                rowList->select(0);
                rowTree.update_layout();
                buttonClicks = 0;
                int activatedRow = -1;
                auto actWatch = rowList->on_activate([&](std::size_t i) { activatedRow = static_cast<int>(i); });
                require(rowTree.focus(rowButtons[0].get()) && rowButtons[0]->focused(), "Focus row 0 button for type-ahead");
                for (wchar_t c : std::wstring{L"new"}) {
                    rowTree.key({static_cast<unsigned>(towupper(c)), true});
                    rowTree.text_input({&c, 1});
                }
                rowTree.update_layout();
                require(rowList->current() == 150 && rowList->focused() && !rowButtons[0]->focused(),
                    "Type-ahead from row content left focus on the hidden row button");
                const wchar_t sp = L' ', y = L'y';
                require(rowTree.key({VK_SPACE, true}) && rowTree.text_input({&sp, 1}), "Space after row-content type-ahead");
                rowTree.key({'Y', true});
                rowTree.text_input({&y, 1});
                require(buttonClicks == 0 && activatedRow == -1,
                    "Space after type-ahead clicked the hidden button or activated early");
                require(rowTree.key({VK_RETURN, true}) && activatedRow == 150 && buttonClicks == 0,
                    "Enter after type-ahead clicked the hidden button instead of activating the matched row");
            }

            // Unmatched type-ahead from a row button (even scrolled offscreen) transfers focus to
            // a focusable list so an immediate Space press does not activate the row button.
            rowList->set_items(rowItems);
            rowList->select(0);
            rowTree.update_layout();
            buttonClicks = 0;
            int unmatchedAct{};
            auto uActWatch = rowList->on_activate([&](std::size_t) { ++unmatchedAct; });
            require(rowTree.focus(rowButtons[0].get()) && rowButtons[0]->focused(), "Focus row 0 button for unmatched search");
            rowList->set_scroll_offset(640);
            rowTree.update_layout();
            const wchar_t q = L'q', sp = L' ';
            rowTree.key({'Q', true});
            require(rowTree.text_input({&q, 1}) && rowList->focused() && !rowButtons[0]->focused(),
                "Unmatched type-ahead from row content did not transfer focus to the list");
            rowTree.key({VK_SPACE, true});
            rowTree.text_input({&sp, 1});
            rowTree.key({VK_SPACE, false});
            require(buttonClicks == 0 && unmatchedAct == 0,
                "Space after unmatched type-ahead from row content activated the button or row");
        }
    }

    // After jumping away from a focused row button with End, layout discards the old offscreen
    // row so realized_count() stays bounded and Tab does not jump back to row 0.
    for (const auto mode : {ui::ListSelection::single, ui::ListSelection::multiple}) {
        std::vector<std::shared_ptr<ui::Button>> jumpBtns(200);
        ui::Items jumpItems{200, [](std::size_t i) { return L"Row " + std::to_wstring(i); }};
        jumpItems.content = [&](std::size_t i) -> std::shared_ptr<Element> {
            auto b = std::make_shared<ui::Button>(L"J" + std::to_wstring(i), [] {});
            b->set_preferred_size({40, 20});
            jumpBtns[i] = b;
            return b;
        };
        auto jumpList = std::make_shared<ui::List>(L"Jump", std::move(jumpItems), 32.f, 160.f, ui::ListRole::list, mode);
        ElementTree jumpTree(jumpList);
        jumpTree.set_viewport({200, 160});
        jumpTree.update_layout();
        jumpList->select(0);
        jumpTree.update_layout();
        require(jumpTree.focus(jumpBtns[0].get()) && jumpBtns[0]->focused(), "Focus row 0 button before End");
        require(jumpTree.key({VK_END, true}), "End from row 0 button");
        jumpTree.update_layout();
        const double endOffset = jumpList->scroll_offset();
        require(jumpList->current() == 199 && jumpList->focused() && jumpList->realized_count() == 5,
            "Offscreen previously focused row stayed realized after focus transferred to the list");
        require(jumpTree.move_focus() && jumpBtns[195] && jumpBtns[195]->focused() &&
            jumpList->scroll_offset() == endOffset,
            "Tab after End jumped back to the old offscreen row 0 button");

        // Ordinary focus exit (Shift+Tab to the list, code focusing the list, or focus leaving to
        // an external control) also schedules disposal of an offscreen row kept only for focus.
        auto outer = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto afterBtn = std::make_shared<ui::Button>(L"After", [] {});
        afterBtn->set_preferred_size({60, 24});
        std::vector<std::shared_ptr<ui::Button>> exitBtns(40);
        ui::Items exitItems{40, [](std::size_t i) { return L"Row " + std::to_wstring(i); }};
        exitItems.content = [&](std::size_t i) -> std::shared_ptr<Element> {
            auto b = std::make_shared<ui::Button>(L"X" + std::to_wstring(i), [] {});
            b->set_preferred_size({40, 20});
            exitBtns[i] = b;
            return b;
        };
        auto exitList = std::make_shared<ui::List>(L"Exit", std::move(exitItems), 32.f, 160.f, ui::ListRole::list, mode);
        outer->add(exitList);
        outer->add(afterBtn);
        ElementTree exitTree(outer);
        exitTree.set_viewport({200, 200});
        exitTree.update_layout();
        exitList->select(22);
        exitTree.update_layout();
        require(exitTree.focus(exitBtns[0].get()) && exitBtns[0]->focused(), "Focus unselected row 0 button");
        exitList->set_scroll_offset(640);
        exitTree.update_layout();
        require(exitBtns[0]->focused(), "Offscreen row 0 button lost focus before Shift+Tab");
        // (a) Shift+Tab to List, then Tab -> must discard row 0 and focus row 20's button at offset 640.
        require(exitTree.move_focus(true) && exitList->focused(), "Shift+Tab from offscreen row 0 to List");
        require(exitTree.move_focus(false) && exitBtns[20] && exitBtns[20]->focused() &&
            exitList->scroll_offset() == 640 && exitList->realized_count() == 5u,
            "Tab after Shift+Tab returned to the discarded offscreen row 0 button");
        // (b) Code focusing List after scrolling offscreen, then Tab -> must discard row 0.
        exitList->set_scroll_offset(0);
        exitTree.update_layout();
        require(exitTree.focus(exitBtns[0].get()), "Re-focus row 0 button for programmatic focus exit");
        exitList->set_scroll_offset(640);
        exitTree.update_layout();
        require(exitTree.focus(exitList.get()) && exitTree.move_focus(false) &&
            exitBtns[20] && exitBtns[20]->focused() && exitList->scroll_offset() == 640 &&
            exitList->realized_count() == 5u,
            "Tab after programmatic focus to List returned to the offscreen row 0 button");
        // (c) Clicking/focusing external button after List, then Shift+Tab -> must discard row 0.
        exitList->set_scroll_offset(0);
        exitTree.update_layout();
        require(exitTree.focus(exitBtns[0].get()), "Re-focus row 0 button for external focus exit");
        exitList->set_scroll_offset(640);
        exitTree.update_layout();
        require(exitTree.focus(afterBtn.get()) && afterBtn->focused(), "Focus external button after List");
        exitTree.update_layout();
        require(exitList->realized_count() == 5u &&
            exitTree.move_focus(true) && exitBtns[24] && exitBtns[24]->focused() &&
            exitList->scroll_offset() == 640,
            "Offscreen row 0 remained realized after focus moved to an external button");
    }

    // When on_selection redirects focus to another row's button during End or go_to, automatic
    // reveal must not scroll that newly focused control offscreen; however, when on_selection
    // changes or loses focus outside the list (e.g., disabling a focused toolbar button),
    // go_to/End/type_ahead must still reveal the selected row.
    {
        auto wrap = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto toolbarBtn = std::make_shared<ui::Button>(L"Toolbar", [] {});
        toolbarBtn->set_preferred_size({80, 24});
        auto otherOutside = std::make_shared<ui::Button>(L"OtherOut", [] {});
        otherOutside->set_preferred_size({80, 24});
        std::vector<std::shared_ptr<ui::Button>> endBtns(200);
        ui::Items endItems{200, [](std::size_t i) { return L"Row " + std::to_wstring(i); }};
        endItems.content = [&](std::size_t i) -> std::shared_ptr<Element> {
            auto b = std::make_shared<ui::Button>(L"E" + std::to_wstring(i), [] {});
            b->set_preferred_size({40, 20});
            endBtns[i] = b;
            return b;
        };
        auto endList = std::make_shared<ui::List>(L"EndRedirect", std::move(endItems), 32.f, 160.f);
        wrap->add(toolbarBtn);
        wrap->add(otherOutside);
        wrap->add(endList);
        ElementTree endTree(wrap);
        endTree.set_viewport({200, 220});
        endTree.update_layout();
        enum class RedirectMode { row1, disableOutside, focusOutside } mode = RedirectMode::row1;
        auto sel = endList->on_selection([&](ui::List::Index idx) {
            if (idx != 199) { return; }
            if (mode == RedirectMode::row1 && endBtns[1]) { (void)endBtns[1]->request_focus(); }
            else if (mode == RedirectMode::disableOutside) { toolbarBtn->set_enabled(false); }
            else if (mode == RedirectMode::focusOutside) { (void)otherOutside->request_focus(); }
        });
        require(endTree.focus(endList.get()), "Focus list before End redirect");
        require(endTree.key({VK_END, true}), "End key with redirecting on_selection");
        endTree.update_layout();
        require(endBtns[1]->focused() && endList->scroll_offset() == 0 &&
            endBtns[1]->viewport_bounds(true).height == endBtns[1]->bounds().height &&
            endBtns[1]->viewport_bounds(true).height > 0,
            "List::navigate scrolled the button focused by on_selection offscreen");
        endList->select(0);
        endTree.update_layout();
        require(endTree.focus(endList.get()) && endList->go_to(199), "go_to with redirecting on_selection");
        endTree.update_layout();
        require(endBtns[1]->focused() && endList->scroll_offset() == 0 &&
            endBtns[1]->viewport_bounds(true).height == endBtns[1]->bounds().height &&
            endBtns[1]->viewport_bounds(true).height > 0,
            "List::go_to scrolled the button focused by on_selection offscreen");

        // Disabling a focused outside button during on_selection must still reveal row 199.
        mode = RedirectMode::disableOutside;
        endList->select(0);
        endList->set_scroll_offset(0);
        endTree.update_layout();
        require(endTree.focus(toolbarBtn.get()) && toolbarBtn->focused(), "Focus outside toolbar button");
        require(endList->go_to(199), "go_to(199) disabling outside focused button");
        endTree.update_layout();
        require(!toolbarBtn->enabled() && endList->scroll_offset() == 6240,
            "go_to skipped reveal when on_selection disabled a focused button outside the list");
        toolbarBtn->set_enabled(true);

        // Focusing another outside button during on_selection must still reveal row 199 on both go_to and End.
        mode = RedirectMode::focusOutside;
        endList->select(0);
        endList->set_scroll_offset(0);
        endTree.update_layout();
        require(endTree.focus(toolbarBtn.get()) && endList->go_to(199), "go_to(199) focusing another outside button");
        endTree.update_layout();
        require(otherOutside->focused() && endList->scroll_offset() == 6240,
            "go_to skipped reveal when on_selection focused a control outside the list");
        endList->select(0);
        endList->set_scroll_offset(0);
        endTree.update_layout();
        require(endTree.focus(endList.get()) && endTree.key({VK_END, true}), "End focusing an outside button");
        endTree.update_layout();
        require(otherOutside->focused() && endList->scroll_offset() == 6240,
            "End skipped reveal when on_selection focused a control outside the list");
    }

    // If findPrefix moves focus into a row's button during lookup and returns a distant row,
    // type_ahead must reject the stale match instead of scrolling that button offscreen.
    {
        std::vector<std::shared_ptr<ui::Button>> fpBtns(200);
        ui::Items fpItems{200, [](std::size_t i) { return L"Row " + std::to_wstring(i); }};
        fpItems.content = [&](std::size_t i) -> std::shared_ptr<Element> {
            auto b = std::make_shared<ui::Button>(L"F" + std::to_wstring(i), [] {});
            b->set_preferred_size({40, 20});
            fpBtns[i] = b;
            return b;
        };
        fpItems.findPrefix = [&](std::wstring_view, std::size_t) -> ui::List::Index {
            if (fpBtns[1]) { (void)fpBtns[1]->request_focus(); }
            return 199u;
        };
        auto fpList = std::make_shared<ui::List>(L"FPFocus", std::move(fpItems), 32.f, 160.f);
        ElementTree fpTree(fpList);
        fpTree.set_viewport({200, 160});
        fpTree.update_layout();
        fpList->select(0);
        fpTree.update_layout();
        require(fpTree.focus(fpList.get()), "Focus list before findPrefix redirect");
        const wchar_t r = L'r';
        require(fpList->type_ahead({&r, 1}) && fpBtns[1]->focused() &&
            fpList->selected() == 0 && fpList->scroll_offset() == 0,
            "findPrefix focusing a row button still applied its stale distant match");
    }

    // Type-ahead keeps accumulating across keystrokes even when on_selection moves focus into
    // each matched row's content (both label scan and findPrefix), and invalidates the prefix
    // once focus leaves that row descendant for a control outside the list.
    for (const bool withFinder : {false, true}) {
        const std::vector<std::wstring> words{L"Alpha", L"Nab", L"Nebraska", L"New York", L"Echo"};
        std::vector<std::shared_ptr<ui::Button>> rowBtns(words.size());
        ui::Items items{words.size(), [&](std::size_t i) { return words[i]; }};
        items.content = [&](std::size_t i) -> std::shared_ptr<Element> {
            auto b = std::make_shared<ui::Button>(L"R" + std::to_wstring(i), [] {});
            b->set_preferred_size({40, 20});
            rowBtns[i] = b;
            return b;
        };
        if (withFinder) {
            items.findPrefix = [&](std::wstring_view q, std::size_t start) -> ui::List::Index {
                for (std::size_t k = 0; k < words.size(); ++k) {
                    const auto idx = (start + k) % words.size();
                    if (words[idx].size() >= q.size() &&
                        CompareStringOrdinal(words[idx].data(), static_cast<int>(q.size()),
                                             q.data(), static_cast<int>(q.size()), TRUE) == CSTR_EQUAL) {
                        return idx;
                    }
                }
                return {};
            };
        }
        auto wrap = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto outside = std::make_shared<ui::Button>(L"Out", [] {});
        outside->set_preferred_size({60, 24});
        auto list = std::make_shared<ui::List>(L"RedirectTA", std::move(items), 32.f, 160.f);
        int acts{};
        auto onAct = list->on_activate([&](std::size_t) { ++acts; });
        bool redirect = true;
        auto onSel = list->on_selection([&](ui::List::Index idx) {
            if (redirect && idx && rowBtns[*idx]) { (void)rowBtns[*idx]->request_focus(); }
        });
        wrap->add(list);
        wrap->add(outside);
        ElementTree t(wrap);
        t.set_viewport({200, 200});
        t.update_layout();
        require(t.focus(list.get()), "Focus redirect type-ahead list");
        for (wchar_t c : std::wstring{L"new"}) {
            t.key({static_cast<unsigned>(towupper(c)), true});
            t.text_input({&c, 1});
            t.update_layout();
        }
        require(list->current() == 3 && rowBtns[3] && rowBtns[3]->focused(),
            "Type-ahead reset prefix when on_selection moved focus into the selected row");

        // Leaving focus from rowBtns[3] to outside and returning to list invalidates the prefix
        // for both Space activation and subsequent typing.
        redirect = false;
        require(t.focus(outside.get()) && t.focus(list.get()), "Leave row descendant to outside and return");
        require(t.key({VK_SPACE, true}) && acts == 1,
            "Prefix started while row descendant held focus survived focus leaving the list");
        const wchar_t e = L'e';
        require(t.text_input({&e, 1}) && list->current() == 4,
            "Typing after focus left and returned did not start a fresh prefix");
    }

    // List navigation, tree keys, and Ctrl+A must preserve focus changes made by on_selection,
    // and transfer focus from row content when on_selection does not redirect focus.
    {
        std::vector<std::shared_ptr<ui::Button>> btns(4);
        ui::Items treeItems{4, [](std::size_t i) { return L"Node " + std::to_wstring(i); }};
        treeItems.level = [](std::size_t i) -> std::size_t { return i == 0 ? 0 : 1; };
        treeItems.expanded = [](std::size_t i) -> std::optional<bool> { return i == 0 ? std::optional{true} : std::nullopt; };
        treeItems.content = [&](std::size_t i) -> std::shared_ptr<Element> {
            auto b = std::make_shared<ui::Button>(L"Act " + std::to_wstring(i), [] {});
            b->set_preferred_size({40, 20});
            btns[i] = b;
            return b;
        };
        auto tList = std::make_shared<ui::List>(L"Tree", treeItems, 32.f, 160.f, ui::ListRole::list, ui::ListSelection::multiple);
        ElementTree tTree(tList);
        tTree.set_viewport({200, 160});
        tTree.update_layout();
        tList->select(0);
        tTree.update_layout();

        // List focused -> on_selection focuses row 1's button -> Down must keep focus on row 1's button.
        bool focusChildOnSelect = true;
        auto selConn = tList->on_selection([&](ui::List::Index idx) {
            if (focusChildOnSelect && idx && btns[*idx]) { (void)btns[*idx]->request_focus(); }
        });
        require(tTree.focus(tList.get()) && tList->focused(), "Focus tree list");
        require(tTree.key({VK_DOWN, true}) && btns[1]->focused(),
            "List::navigate overrode focus set by on_selection");

        // Same for tree_key (Right/Left) and Ctrl+A.
        focusChildOnSelect = false;
        require(tTree.focus(btns[1].get()) && btns[1]->focused(), "Focus child button before Left");
        require(tTree.key({VK_LEFT, true}) && tList->current() == 0 && tList->focused(),
            "tree_key(Left) did not transfer focus from row content");
        require(tTree.focus(btns[0].get()) && btns[0]->focused(), "Focus parent button before Right");
        require(tTree.key({VK_RIGHT, true}) && tList->current() == 1 && tList->focused(),
            "tree_key(Right) did not transfer focus from row content");
        require(tTree.focus(btns[1].get()) && btns[1]->focused(), "Focus child button before Ctrl+A");
        require(tTree.key({'A', true, false, true}) && tList->selected_rows().size() == 4 && tList->focused(),
            "Ctrl+A did not transfer focus from row content");

        // When on_selection redirects focus on tree_key(Right), preserve the callback's focus.
        tList->select(0);
        tTree.update_layout();
        focusChildOnSelect = true;
        require(tTree.focus(btns[0].get()) && btns[0]->focused(), "Focus row 0 button before redirecting Right");
        require(tTree.key({VK_RIGHT, true}) && btns[1]->focused(),
            "tree_key(Right) overrode focus set by on_selection");

        // Expanding or collapsing a tree row from a focused button inside its content transfers
        // focus to the list before on_expand runs replace_items(), keeping keyboard navigation alive.
        {
            bool isOpen = false;
            std::vector<std::shared_ptr<ui::Button>> expBtns(3);
            const auto makeItems = [&](bool open) {
                ui::Items it{open ? 3u : 1u, [](std::size_t i) { return L"Node " + std::to_wstring(i); }};
                it.level = [](std::size_t i) -> std::size_t { return i == 0 ? 0 : 1; };
                it.expanded = [open](std::size_t i) -> std::optional<bool> {
                    return i == 0 ? std::optional{open} : std::nullopt;
                };
                it.content = [&](std::size_t i) -> std::shared_ptr<Element> {
                    auto b = std::make_shared<ui::Button>(L"Exp " + std::to_wstring(i), [] {});
                    b->set_preferred_size({40, 20});
                    expBtns[i] = b;
                    return b;
                };
                return it;
            };
            auto expList = std::make_shared<ui::List>(L"ExpTree", makeItems(false), 32.f, 160.f);
            auto onExp = expList->on_expand([&](std::size_t idx, bool open) {
                isOpen = open;
                expList->replace_items(makeItems(open), idx, idx);
            });
            ElementTree expTree(expList);
            expTree.set_viewport({200, 160});
            expTree.update_layout();
            expList->select(0);
            expTree.update_layout();
            // Expand (Right) from row 0's button.
            require(expTree.focus(expBtns[0].get()) && expBtns[0]->focused(), "Focus folded row 0 button");
            require(expTree.key({VK_RIGHT, true}) && isOpen && expList->focused(),
                "Expanding a tree row from row content dropped focus during replace_items");
            expTree.update_layout();
            require(expTree.key({VK_DOWN, true}) && expList->current() == 1,
                "Keyboard navigation stopped after expanding from row content");
            // Collapse (Left) from row 0's button.
            expList->select(0);
            expTree.update_layout();
            require(expTree.focus(expBtns[0].get()) && expBtns[0]->focused(), "Focus expanded row 0 button");
            require(expTree.key({VK_LEFT, true}) && !isOpen && expList->focused(),
                "Collapsing a tree row from row content dropped focus during replace_items");
            expTree.update_layout();
            require(expTree.key({VK_HOME, true}) && expList->current() == 0,
                "Keyboard navigation stopped after collapsing from row content");
        }
    }

    // Space extends a live type-ahead prefix instead of activating/toggling the row, while navigation
    // keys, clicks, and focus changes clear the prefix so subsequent Space activates normally.
    {
        int activated{};
        auto searchRoot = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto other = std::make_shared<ui::Button>(L"Other", [] {});
        other->set_preferred_size({80, 24});
        std::shared_ptr<ui::Button> row0Btn;
        auto searchItems = ui::Items::strings({L"Alpha", L"New Jersey", L"New York", L"Omega"});
        searchItems.content = [&](std::size_t i) -> std::shared_ptr<Element> {
            if (i != 0) { return nullptr; }
            row0Btn = std::make_shared<ui::Button>(L"Inside", [] {});
            row0Btn->set_preferred_size({40, 20});
            row0Btn->set_align(layout::Align::start);
            return row0Btn;
        };
        auto searchList = std::make_shared<ui::List>(L"Cities", searchItems, 32.f, 160.f);
        auto watchAct = searchList->on_activate([&](std::size_t) { ++activated; });
        searchRoot->add(searchList);
        searchRoot->add(other);
        ElementTree searchTree(searchRoot);
        searchTree.set_viewport({200, 200});
        searchTree.update_layout();
        require(!searchList->type_ahead(L"\x7F"), "type_ahead accepted DEL (0x7F)");
        require(searchTree.focus(searchList.get()), "Focus search list");
        for (wchar_t c : std::wstring{L"new"}) {
            searchTree.key({static_cast<unsigned>(towupper(c)), true});
            searchTree.text_input({&c, 1});
        }
        const wchar_t sp = L' ', y = L'y';
        require(searchTree.key({VK_SPACE, true}) && searchTree.text_input({&sp, 1}), "Space during type-ahead");
        searchTree.key({'Y', true});
        searchTree.text_input({&y, 1});
        require(searchList->current() == 2 && activated == 0,
            "Space during type-ahead activated the row instead of extending the search");
        require(searchTree.key({VK_DOWN, true}) && searchList->current() == 3, "Down after type-ahead");
        require(searchTree.key({VK_SPACE, true}) && activated == 1,
            "Space after Down navigation did not activate the row");

        // Focus loss on the list clears the prefix so returning within 1s lets Space activate.
        const wchar_t n = L'n';
        require(searchList->type_ahead({&n, 1}), "Type n before list focus loss");
        require(searchTree.focus(other.get()) && searchTree.focus(searchList.get()), "Leave and return focus to list");
        require(searchTree.key({VK_SPACE, true}) && activated == 2,
            "Space after list focus loss was swallowed by a stale prefix");

        // Focus leaving a row descendant (when the list did not take focus) also invalidates the prefix.
        searchList->select(0);
        searchTree.update_layout();
        searchList->set_focusable(false);
        require(searchTree.focus(row0Btn.get()) && row0Btn->focused(), "Focus row 0 descendant");
        const wchar_t q = L'q';
        require(searchTree.text_input({&q, 1}) && row0Btn->focused(), "Unmatched type-ahead from row descendant");
        searchList->set_focusable(true);
        require(searchTree.focus(other.get()) && searchTree.focus(searchList.get()), "Leave row descendant and return to list");
        require(searchTree.key({VK_SPACE, true}) && activated == 3,
            "Prefix started from a row descendant survived focus leaving the list");

        // Clicking a row clears the prefix so immediate Space activates that row.
        require(searchList->type_ahead({&n, 1}), "Type n before click");
        searchTree.pointer({PointerEvent::Kind::down, {100, 3 * 32 + 10}, PointerEvent::Button::left});
        searchTree.pointer({PointerEvent::Kind::up, {100, 3 * 32 + 10}, PointerEvent::Button::left});
        require(searchList->current() == 3 && searchTree.key({VK_SPACE, true}) && activated == 4,
            "Pointer click in list did not clear the type-ahead prefix");

        // Pressing the scrollbar track on an overflowing list also clears the type-ahead prefix.
        {
            int barAct{};
            auto barList = std::make_shared<ui::List>(L"Overflow",
                ui::Items{20, [](std::size_t i) { return i == 2 ? std::wstring{L"New York"} : L"Row " + std::to_wstring(i); }},
                32.f, 128.f);
            auto watchBar = barList->on_activate([&](std::size_t) { ++barAct; });
            ElementTree barTree(barList);
            barTree.set_viewport({200, 128});
            barTree.update_layout();
            require(barTree.focus(barList.get()), "Focus overflowing list");
            require(barList->type_ahead({&n, 1}) && barList->current() == 2, "Seed prefix before scrollbar press");
            // Press the scrollbar track at x=196 (inside 12 DIP barReach) below the thumb.
            require(barTree.pointer({PointerEvent::Kind::down, {196, 110}, PointerEvent::Button::left}) &&
                barList->scroll_offset() > 0, "Scrollbar track press did not page");
            barTree.pointer({PointerEvent::Kind::up, {196, 110}, PointerEvent::Button::left});
            require(barTree.key({VK_SPACE, true}) && barAct == 1,
                "Scrollbar press retained the type-ahead prefix");
        }

        // Reentrant focus loss during label scan or findPrefix must not apply stale results.
        for (const bool withFinder : {false, true}) {
            auto rRoot = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
            auto rOther = std::make_shared<ui::Button>(L"Away", [] {});
            rOther->set_preferred_size({60, 24});
            const std::vector<std::wstring> words{L"Alpha", L"Beta", L"Gamma", L"Zulu"};
            std::shared_ptr<ui::List> rList;
            ElementTree* rTreePtr{};
            bool deflect{};
            ui::Items rItems{words.size(), [&](std::size_t i) {
                if (!withFinder && deflect && i == 1) {
                    deflect = false;
                    (void)rTreePtr->focus(rOther.get());
                }
                return words[i];
            }};
            if (withFinder) {
                rItems.findPrefix = [&](std::wstring_view, std::size_t) -> ui::List::Index {
                    if (deflect) {
                        deflect = false;
                        (void)rTreePtr->focus(rOther.get());
                    }
                    return 3u;
                };
            }
            rList = std::make_shared<ui::List>(L"Reentrant", std::move(rItems), 32.f, 160.f);
            rRoot->add(rList);
            rRoot->add(rOther);
            ElementTree rTree(rRoot);
            rTreePtr = &rTree;
            rTree.set_viewport({200, 200});
            rTree.update_layout();
            rList->select(0);
            require(rTree.focus(rList.get()), "Focus reentrant list");
            deflect = true;
            const wchar_t z = L'z';
            require(rList->type_ahead({&z, 1}) && rOther->focused() && rList->selected() == 0,
                "Clearing prefix during label scan or findPrefix selected the wrong row");
        }

        // Multi-selection list: Space during live type-ahead must not collapse multi-selection.
        auto multi = std::make_shared<ui::List>(L"Multi",
            ui::Items::strings({L"Alpha", L"New Jersey", L"New York", L"Omega"}),
            32.f, 160.f, ui::ListRole::list, ui::ListSelection::multiple);
        ElementTree multiTree(multi);
        multiTree.set_viewport({200, 160});
        multiTree.update_layout();
        require(multiTree.focus(multi.get()), "Focus multi list");
        multi->select(0);
        multi->select(1, SelectionAction::add);
        require(multi->selected_rows().size() == 2, "Multi selection setup");
        const wchar_t qm = L'q';
        multiTree.key({'Q', true});
        multiTree.text_input({&qm, 1});
        require(multiTree.key({VK_SPACE, true}) && multi->selected_rows().size() == 2,
            "Multi-list Space during live type-ahead collapsed the selection");

        // Calling close() from a label callback while already closed must not drop the search.
        // Start from row 0 so the scan visits row 1 before reaching "Zulu" at row 3.
        bool closeFired{};
        auto host = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto awayBtn = std::make_shared<ui::Button>(L"Away", [] {});
        awayBtn->set_preferred_size({60, 24});
        const std::vector<std::wstring> dropLabels{L"Alpha", L"New Jersey", L"New York", L"Zulu"};
        std::shared_ptr<ui::Dropdown> dropdown;
        bool closeOnLabel{};
        ui::Items dropItems{dropLabels.size(), [&](std::size_t i) {
            if (closeOnLabel && i == 1 && dropdown) {
                closeFired = true;
                dropdown->close();
            }
            return dropLabels[i];
        }};
        dropdown = std::make_shared<ui::Dropdown>(L"City", std::move(dropItems));
        host->add(dropdown);
        host->add(awayBtn);
        auto popupHost = std::make_shared<ui::PopupHost>(host);
        ElementTree dropTree(popupHost);
        dropTree.set_viewport({200, 200});
        dropTree.update_layout();
        require(dropTree.focus(dropdown.get()), "Focus closed dropdown");
        for (wchar_t c : std::wstring{L"new"}) {
            dropTree.key({static_cast<unsigned>(towupper(c)), true});
            dropTree.text_input({&c, 1});
        }
        require(dropTree.key({VK_SPACE, true}) && dropTree.key({VK_SPACE, false}) && !dropdown->expanded() &&
            dropTree.text_input({&sp, 1}), "Space during closed dropdown type-ahead opened the popup");
        dropTree.key({'Y', true});
        dropTree.text_input({&y, 1});
        require(dropdown->selected() == 2 && !dropdown->expanded(), "Closed dropdown type-ahead with Space failed");

        // Focus loss clears closed dropdown prefix so Space reopens normally.
        require(dropTree.focus(awayBtn.get()) && dropTree.focus(dropdown.get()), "Refocus dropdown after focus loss");
        require(dropTree.key({VK_SPACE, true}) && dropTree.key({VK_SPACE, false}) && dropdown->expanded(),
            "Closed dropdown prefix survived focus loss");
        dropdown->close();

        // Starting Space key press before any type-ahead must release cleanly even if text arrives mid-press.
        require(dropTree.key({VK_SPACE, true}) && dropdown->state().pressed, "Start Space press on closed dropdown");
        dropTree.text_input({&n, 1});
        require(dropTree.key({VK_SPACE, false}) && !dropdown->state().pressed && dropdown->expanded(),
            "Closed dropdown Space press stayed stuck after mid-press text input");
        dropdown->close();

        // Calling close() from a label callback while already closed must not drop the search.
        dropdown->set_selected(0);
        closeFired = false;
        closeOnLabel = true;
        const wchar_t z = L'z';
        require(dropTree.text_input({&z, 1}) && closeFired && dropdown->selected() == 3,
            "close() on an already-closed Dropdown dropped its live type-ahead search");
        closeOnLabel = false;

        // Open dropdown: Space during type-ahead keeps popup open and extends search.
        dropdown->set_selected(0);
        require(dropdown->open() && dropdown->expanded(), "Open dropdown");
        for (wchar_t c : std::wstring{L"new"}) {
            dropTree.key({static_cast<unsigned>(towupper(c)), true});
            dropTree.text_input({&c, 1});
        }
        require(dropTree.key({VK_SPACE, true}) && dropdown->expanded() && dropTree.text_input({&sp, 1}),
            "Space during open dropdown type-ahead committed early");
        dropTree.key({'Y', true});
        dropTree.text_input({&y, 1});
        require(dropdown->expanded(), "Open dropdown closed during type-ahead");
        dropTree.key({VK_RETURN, true});
        require(!dropdown->expanded() && dropdown->selected() == 2, "Open dropdown did not commit Space type-ahead match");

        // Detached closed-dropdown findPrefix dispatching nested text input must supersede the outer search.
        {
            const std::vector<std::wstring> nestedLabels{L"New York", L"Nab"};
            auto nestedDrop = std::make_shared<ui::Dropdown>(L"Nested", ui::Items::strings(nestedLabels));
            auto nestedHost = std::make_shared<ui::PopupHost>(nestedDrop);
            ElementTree nestedTree(nestedHost);
            nestedTree.set_viewport({200, 120});
            nestedTree.update_layout();
            ui::Items nestedItems{nestedLabels.size(), [&](std::size_t i) { return nestedLabels[i]; }};
            bool reentered{};
            nestedItems.findPrefix = [&](std::wstring_view q, std::size_t) -> ui::List::Index {
                if (q == L"n" && !std::exchange(reentered, true)) {
                    const wchar_t e = L'e';
                    (void)nestedTree.text_input({&e, 1});
                    return 1u;
                }
                if (q == L"ne") { return 0u; }
                return {};
            };
            nestedDrop->set_items(std::move(nestedItems));
            nestedDrop->set_selected(0);
            require(nestedTree.focus(nestedDrop.get()), "Focus nested dropdown");
            const wchar_t n2 = L'n';
            require(nestedTree.text_input({&n2, 1}) && reentered && nestedDrop->selected() == 0,
                "Outer detached dropdown search overwrote newer nested text input");
        }
    }
}

int virtualization(const testing::Options&) {
    for (bool hideParent : {false, true}) {
        auto page = std::make_shared<Element>();
        auto rows = std::make_shared<ui::List>(L"Rows", ui::Items{10000, [](std::size_t i) { return std::to_wstring(i); }}, 20, 100);
        page->add(rows);
        ElementTree tree(page);
        tree.set_viewport({200, 100});
        tree.update_layout();
        Element& hidden = hideParent ? *page : static_cast<Element&>(*rows);
        hidden.set_collapsed(true);
        for (std::size_t i = 10; i < 210; ++i) {
            require(rows->select(i), "A hidden page rejected a selection");
            tree.update_layout();
        }
        require(rows->realized_count() <= 6, "A hidden list kept every previous selection");
        hidden.set_collapsed(false);
        tree.update_layout();
        require(rows->selected() == 209 && rows->realized_count() == 6, "The page lost its offscreen selection");
    }
    deep_scroll();
    reveal_row_content();
    std::size_t labels{};
    auto list = std::make_shared<ui::List>(L"Library", ui::Items{1000000, [&](std::size_t i) {
        ++labels;
        return L"Track " + std::to_wstring(i);
    }}, 24, 120);
    ElementTree tree(list);
    tree.set_viewport({200, 120});
    tree.update_layout();
    require(list->realized_count() == 5 && labels == 5, "List eagerly realized its source");
    require(list->request_focus(), "List focus");
    tree.key({VK_END, true});
    tree.update_layout();
    require(list->selected() == 999999 && list->scroll_offset() == list->scroll_limit() &&
            list->realized_count() == 5 && labels <= 10, "Keyboard jump scanned the list");
    list->set_scroll_offset(12);
    tree.update_layout();
    require(list->selected() == 999999 && list->realized_count() == 7, "Offscreen selection or partial row");
    const auto reads = labels;
    tree.set_viewport({240, 120});
    tree.update_layout();
    require(reads == labels, "Resizing recreated realized rows");
    list->set_items(ui::Items::strings({L"One", L"Two"}));
    tree.update_layout();
    require(!list->selected() && !list->scroll_offset() && list->realized_count() == 2, "Model reset");
    auto resetOnSelection = list->on_selection([&](ui::List::Index i) {
        if (i) { list->set_items({}); }
    });
    tree.key({VK_END, true});
    tree.update_layout();
    require(!list->selected() && !list->realized_count(), "Navigation reused a row removed by a selection observer");
    return 0;
}
}
// A menu or dropdown never chooses a row that cannot be selected, such as a heading, though the
// keyboard and the pointer can rest on it.
void changing_choices() {
    {
        ui::Dropdown closed(L"Sort", ui::Items{1000, [](std::size_t i) { return std::to_wstring(i); }});
        for (std::size_t i = 0; i < 100; ++i) { closed.set_selected(i); }
        require(closed.selected() == 99 && closed.popup().realized_count() <= 1, "A closed dropdown kept obsolete choices");
    }
    auto picker = std::make_shared<ui::Dropdown>(L"Sort", ui::Items{});
    int calls{};
    auto watch = picker->on_selection([&](ui::List::Index) { ++calls; });
    auto items = ui::Items::strings({L"Name"});
    items.label = [&](std::size_t) {
        // Replace the model while reading the committed value, after row construction.
        if (picker->popup().realized_count()) { picker->set_items({}); }
        return L"Name";
    };
    picker->set_items(items);
    picker->set_selected(0);
    require(!picker->selected() && picker->selected_text().empty() && !calls,
        "A label callback committed an obsolete choice");
    items.label = [&](std::size_t) {
        if (picker->popup().realized_count()) { picker.reset(); }
        return L"Name";
    };
    picker->set_items(items);
    picker->set_selected(0);
    require(!picker && !calls, "Released picker published a selection");
}

void detached_choices() {
    enum class Change { remove, release, move, blur };
    for (auto change : {Change::remove, Change::release, Change::move, Change::blur}) {
        auto content = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        content->set_focusable(true);
        auto other = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        other->set_focusable(true);
        auto second = std::make_shared<ui::PopupHost>(other);
        ElementTree destination(second);
        destination.set_viewport({180, 200});
        auto picker = std::make_shared<ui::Dropdown>(L"Sort", ui::Items{});
        bool changeOnRead{};
        auto items = ui::Items::strings({L"Date"});
        items.command = [&](std::size_t) {
            require(picker != nullptr, "Command queried after picker release");
            if (changeOnRead) {
                changeOnRead = false;
                if (change == Change::blur) { require(content->request_focus(), "Could not move focus off the picker"); }
                else { content->remove(*picker); }
                if (change == Change::release) { picker.reset(); }
                if (change == Change::move) {
                    other->add(picker);
                    require(picker->request_focus(), "Moved picker could not regain focus");
                }
            }
            return std::shared_ptr<ui::Command>{};
        };
        picker->set_items(items);
        content->add(picker);
        auto host = std::make_shared<ui::PopupHost>(content);
        ElementTree tree(host);
        tree.set_viewport({180, 200});
        tree.update_layout();
        changeOnRead = true;
        require(!picker->open() && !changeOnRead && host->children().size() == 1 &&
            second->children().size() == 1 && (!picker || !picker->expanded()),
            "A picker opened after losing its host or focus during command lookup");
        if (change == Change::blur) {
            require(content->focused() && picker->open(), "The picker stole focus or could not reopen after a blur");
            picker->close();
        }
        if (change == Change::move) {
            destination.update_layout();
            require(picker->open() && host->children().size() == 1 && second->children().size() == 2,
                "The moved picker did not open in its new host");
            require(other->request_focus() && !picker->expanded() && second->children().size() == 1,
                "Losing focus left the moved picker open");
        }
    }
}

int choices(const testing::Options&) {
    changing_choices();
    detached_choices();
    auto items = ui::Items::strings({L"Sort by", L"Date", L"Sender"});
    items.selectable = [](std::size_t i) { return i != 0; };
    auto content = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
    auto menu = std::make_shared<ui::Menu>(L"View", items, 20, 80);
    auto dropdown = std::make_shared<ui::Dropdown>(L"Sort", items, 20, 80);
    content->add(menu);
    content->add(dropdown);
    auto host = std::make_shared<ui::PopupHost>(content);
    ElementTree tree(host);
    tree.set_viewport({180, 200});
    std::vector<ui::List::Index> chosen;
    auto watch = menu->on_selection([&](ui::List::Index index) { chosen.push_back(index); });
    using Kind = PointerEvent::Kind;
    using Mouse = PointerEvent::Button;

    require(menu->open(), "The menu did not open");
    tree.update_layout();
    require(menu->popup().current() == 0, "The menu did not open on its heading");
    tree.key({VK_RETURN, true});
    require(menu->expanded() && chosen.empty(), "Enter on a heading chose it or closed the menu");
    // The heading spans 32 to 52, under the trigger.
    tree.pointer({Kind::down, {8, 40}, Mouse::left});
    tree.pointer({Kind::up, {8, 40}, Mouse::left});
    require(menu->expanded() && chosen.empty(), "Clicking a heading chose it or closed the menu");
    tree.key({VK_DOWN, true});
    tree.key({VK_RETURN, true});
    require(!menu->expanded() && chosen == std::vector<ui::List::Index>{1}, "Enter on a row did not choose it");
    // A menu's choice is an action: the same row again is raised again.
    require(menu->open(), "The menu did not open again");
    tree.key({VK_DOWN, true});
    tree.key({VK_RETURN, true});
    require(!menu->expanded() && chosen == std::vector<ui::List::Index>{1, 1}, "Choosing the same menu row again raised nothing");
    menu->open();
    tree.update_layout();
    tree.pointer({Kind::down, {8, 60}, Mouse::left});
    tree.pointer({Kind::up, {8, 60}, Mouse::left});
    require(!menu->expanded() && chosen == std::vector<ui::List::Index>{1, 1, 1}, "Clicking the same menu row again raised nothing");

    dropdown->set_selected(1);
    require(dropdown->open(), "The dropdown did not open");
    tree.key({VK_UP, true});
    tree.key({VK_RETURN, true});
    require(dropdown->expanded() && dropdown->selected() == 1 && dropdown->selected_text() == L"Date",
        "A dropdown committed its heading");
    tree.key({VK_ESCAPE, true});
    require(!dropdown->expanded() && dropdown->selected() == 1, "Escape after a heading changed the value");
    // A dropdown's choice is a value: choosing the row it has raises nothing.
    std::vector<ui::List::Index> sorted;
    auto watchSort = dropdown->on_selection([&](ui::List::Index index) { sorted.push_back(index); });
    require(dropdown->open(), "The dropdown did not open again");
    tree.key({VK_RETURN, true});
    require(!dropdown->expanded() && dropdown->selected() == 1 && sorted.empty(), "A dropdown raised a choice that kept its value");
    dropdown->set_selected({});
    tree.text_input(L"s");
    require(!dropdown->selected() && dropdown->popup().current() == 0, "Search chose a heading");
    tree.text_input(L"s");
    require(dropdown->selected() == 2, "Repeated search did not advance past the heading");
    items.findPrefix = [&](std::wstring_view, std::size_t) {
        require(dropdown->open(), "Search could not open dropdown");
        tree.key({VK_DOWN, true}); tree.key({VK_ESCAPE, true});
        return std::nullopt;
    };
    dropdown->set_items(items);
    dropdown->set_selected(1);
    tree.text_input(L"z");
    require(dropdown->selected() == 1, "Search committed a preview cancelled by its callback");
    for (bool openDuringSearch : {true, false}) {
        items.findPrefix = [&, openDuringSearch](std::wstring_view, std::size_t) {
            if (openDuringSearch) { require(dropdown->open(), "Could not open dropdown during search"); }
            else { tree.key({VK_UP, false}); }
            return 2u;
        };
        dropdown->set_items(items);
        dropdown->set_selected(1);
        sorted.clear();
        if (!openDuringSearch) { require(dropdown->open(), "Could not open dropdown before search"); }
        tree.text_input(L"s");
        require(dropdown->popup().selected() == 2, "Nested input lost the preview");
        tree.key({VK_ESCAPE, true});
        require(dropdown->selected() == 1 && sorted.empty(), "Nested input committed the preview");
    }
    // A menu that starts with a separator opens on the row after it.
    auto led = ui::Items::strings({L"", L"Undo"});
    led.separator = [](std::size_t i) { return i == 0; };
    menu->set_items(led);
    require(menu->open() && menu->popup().current() == 1, "A menu opened on its leading separator");
    tree.key({VK_RETURN, true});
    require(!menu->expanded() && chosen.back() == 1, "Enter after a leading separator did not choose the row");
    return 0;
}

// Separator rows are lines between groups: never selected, current or chosen, passed by the
// keyboard, type-ahead and the pointer, and Separators to UI Automation.
int separators(const testing::Options&) {
    auto items = ui::Items::strings({L"Reply", L"Forward", L"Recent", L"Delete"});
    items.separator = [](std::size_t i) { return i == 2; };
    auto list = std::make_shared<ui::List>(L"Actions", items, 32, 200);
    std::size_t activations{};
    auto onActivate = list->on_activate([&](std::size_t) { ++activations; });
    ElementTree tree(list);
    tree.set_viewport({160, 200});
    tree.update_layout();
    require(list->row_bounds(2).height == ui::List::separatorHeight && list->row_bounds(3).y == 73,
        "A separator did not take its own height");
    const Element* separator{};
    for (const auto& row : list->children().front()->children().front()->children()) {
        if (row->bounds().y == 64) { separator = row.get(); }
    }
    require(separator && separator->accessibility()->controlType == UIA_SeparatorControlTypeId &&
        separator->accessibility()->name.empty() && !separator->accessibility()->invoke &&
        !separator->accessibility()->selected, "A separator row was not a plain Separator to UI Automation");
    require(list->request_focus() && list->go_to(1) && list->selected() == 1, "Could not select the row before the separator");
    tree.key({VK_DOWN, true});
    require(list->selected() == 3, "Down did not pass the separator");
    tree.key({VK_UP, true});
    require(list->selected() == 1, "Up did not pass the separator");
    require(!list->select(2) && !list->go_to(2) && list->selected() == 1, "A separator could be selected or gone to");
    list->select(0);
    tree.text_input(L"r");
    require(list->current() != 2, "Type-ahead landed on a separator");
    list->select(1);
    using Kind = PointerEvent::Kind;
    using Mouse = PointerEvent::Button;
    tree.pointer({Kind::down, {8, 68}, Mouse::left});
    tree.pointer({Kind::up, {8, 68}, Mouse::left});
    require(list->selected() == 1 && !activations, "A press on a separator selected or activated it");
    require(testing::throws<std::invalid_argument>([&] { list->replace_items(items, 2); }) &&
        testing::throws<std::invalid_argument>([&] { list->replace_items(items, std::nullopt, 2); }),
        "A separator was accepted as the selected or current row");

    // Separators at the ends: Home and End land on the rows inside them.
    auto ends = ui::Items::strings({L"", L"Mark read", L"", L"Archive", L""});
    ends.separator = [](std::size_t i) { return i % 2 == 0; };
    list->set_items(ends);
    tree.update_layout();
    tree.key({VK_HOME, true});
    require(list->current() == 1, "Home landed on a separator");
    tree.key({VK_END, true});
    require(list->current() == 3, "End landed on a separator");
    tree.set_viewport({160, 48});
    tree.update_layout();
    list->go_to(3);
    tree.key({VK_HOME, true});
    require(list->current() == 1 && list->scroll_offset() == 0, "Home left the leading group separator out of view");
    return 0;
}

// Rows tell UI Automation their place among their peers, which the realized rows alone cannot:
// in a flat list all the rows, in a tree the rows with the same parent, separators left out.
int positions(const testing::Options&) {
    auto items = ui::Items::strings({L"Reply", L"Forward", L"", L"Delete"});
    items.separator = [](std::size_t i) { return i == 2; };
    auto list = std::make_shared<ui::List>(L"Actions", items, 32, 400);
    ElementTree tree(list);
    tree.set_viewport({160, 400});
    tree.update_layout();
    const auto place = [&](std::size_t index) {
        const auto y = list->row_bounds(index).y - list->scroll_offset();
        for (const auto& row : list->children().front()->children().front()->children()) {
            if (row->viewport_bounds().y == y) {
                return row->position_in_set();
            }
        }
        return std::pair{-1, -1};
    };
    require(place(0) == std::pair{1, 3} && place(1) == std::pair{2, 3} && place(2) == std::pair{0, 0} &&
        place(3) == std::pair{3, 3}, "A flat list's rows misreported their place, or counted the separator");

    // Mail, its Inbox and Projects, Projects' Website, then Work.
    auto folders = ui::Items::strings({L"Mail", L"Inbox", L"Projects", L"Website", L"Work"});
    folders.level = [](std::size_t i) { return std::array<std::size_t, 5>{0, 1, 1, 2, 0}[i]; };
    list->set_items(folders);
    tree.update_layout();
    require(place(0) == std::pair{1, 2} && place(1) == std::pair{1, 2} && place(2) == std::pair{2, 2} &&
        place(3) == std::pair{1, 1} && place(4) == std::pair{2, 2}, "A tree's rows did not count their siblings");

    // Start in the middle of a group. A separator at the same level interrupts a run, and
    // a shallower one ends the group even though the separator has no place of its own.
    ui::Items branches{12, [](std::size_t i) { return std::to_wstring(i); }};
    branches.level = [](std::size_t i) { return std::array<std::size_t, 12>{0, 1, 1, 2, 1, 1, 0, 1, 0, 1, 0, 0}[i]; };
    branches.separator = [](std::size_t i) { return i == 2 || i == 6 || i == 10; };
    for (const auto first : {4u, 9u, 11u}) {
        list->replace_items(branches, first);
        tree.update_layout();
        const auto initial = place(first);
        require(place(1) == std::pair{1, 3} && place(2) == std::pair{0, 0} && place(4) == std::pair{2, 3} &&
            place(5) == std::pair{3, 3} && place(7) == std::pair{1, 1} && place(9) == std::pair{1, 1} &&
            place(11) == std::pair{3, 3} && initial == place(first), "A tree counted across a parent or missed a sibling");
    }

    // Left in a tree must skip a shallower separator and reach the enclosing parent, both
    // before and after peer positions are cached.
    for (const bool cached : {false, true}) {
        ui::Items sepTree{7, [](std::size_t i) { return std::to_wstring(i); }};
        // 0: Folder(0), 1: Child(1), 2: Sep(0), 3: Child(1), 4: Sep(1), 5: Leaf(2), 6: Sep(0)
        sepTree.level = [](std::size_t i) { return std::array<std::size_t, 7>{0, 1, 0, 1, 1, 2, 0}[i]; };
        sepTree.separator = [](std::size_t i) { return i == 2 || i == 4 || i == 6; };
        list->set_items(sepTree);
        tree.update_layout();
        if (cached) {
            require(place(1) == std::pair{1, 1} && place(3) == std::pair{1, 1} && place(5) == std::pair{1, 1},
                "Separators did not bound sibling groups");
        }
        require(list->go_to(3) && list->navigate({VK_LEFT, true}) && list->current() == 0,
            "Left stalled on a shallower level-0 separator");
        require(list->go_to(5) && list->navigate({VK_LEFT, true}) && list->current() == 3,
            "Left stalled on a shallower level-1 separator");

        // Leading separator with no non-separator ancestor must stay put without failing.
        ui::Items orphan{2, [](std::size_t i) { return std::to_wstring(i); }};
        orphan.level = [](std::size_t i) { return i; };
        orphan.separator = [](std::size_t i) { return i == 0; };
        list->set_items(orphan);
        tree.update_layout();
        if (cached) { require(place(1) == std::pair{1, 1}, "Orphan child position"); }
        require(list->go_to(1) && list->navigate({VK_LEFT, true}) && list->current() == 1,
            "Left moved onto a leading separator");
    }

    // Accessibility position queries must never change Left navigation across consecutive nested separators.
    for (const int queryRow : {-1, 0, 4}) {
        ui::Items nestedSep{5, [](std::size_t i) { return std::to_wstring(i); }};
        nestedSep.level = [](std::size_t i) { return std::array<std::size_t, 5>{0, 1, 0, 1, 2}[i]; };
        nestedSep.separator = [](std::size_t i) { return i == 2 || i == 3; };
        list->set_items(nestedSep);
        tree.update_layout();
        if (queryRow >= 0) { (void)place(static_cast<std::size_t>(queryRow)); }
        require(list->go_to(4) && list->navigate({VK_LEFT, true}) && list->current() == 1,
            "Accessibility query changed Left navigation across nested separators");
    }

    branches.level = {};
    branches.expanded = [](std::size_t) { return false; };
    list->set_items(branches);
    tree.update_layout();
    require(list->accessibility()->controlType == UIA_TreeControlTypeId && place(4) == std::pair{4, 9} &&
        place(11) == std::pair{9, 9}, "Expansion without levels changed the rows' places");

    std::size_t levels{};
    ui::Items wide{100000, [](std::size_t i) { return std::to_wstring(i); }};
    wide.level = [&](std::size_t) { ++levels; return 0u; };
    list->replace_items(wide, 50000);
    tree.update_layout();
    require(levels == list->realized_count(), "Layout counted siblings outside the viewport");
    levels = 0;
    require(place(50000) == std::pair{50001, 100000} && levels == wide.count - 1,
        "The first position query did not read each other level once");
    levels = 0;
    require(place(0) == std::pair{1, 100000} && !levels, "A second position query read the group again");
    levels = 0;
    list->reveal(99999);
    tree.update_layout();
    require(place(99999) == std::pair{100000, 100000} && levels <= list->realized_count(),
        "Visiting another sibling read the group again");

    const auto last = list->children().front()->children().front()->children().back();
    list->set_items(ui::Items::strings({L"One", L"Two", L"Three"}));
    tree.update_layout();
    require(last->position_in_set() == std::pair{0, 0} && place(2) == std::pair{3, 3},
        "A position query crossed a model replacement");

    bool fail = true;
    wide.level = [&](std::size_t i) {
        if (i == 50000 && std::exchange(fail, false)) { throw std::runtime_error("Missing level"); }
        return 0u;
    };
    list->set_items(wide);
    tree.update_layout();
    require(testing::throws<std::runtime_error>([&] { (void)place(0); }) && place(0) == std::pair{1, 100000},
        "A failed position query left an incomplete sibling group");

    // Ask about the children on both sides before asking about their parents.
    // Row 2 is a separator but still ends the group at the next level.
    const std::array<std::size_t, 13> depths{0, 1, 3, 4, 3, 1, 0, 1, 3, 4, 3, 1, 0};
    std::array<unsigned, depths.size()> visits{};
    ui::Items nested{depths.size(), [](std::size_t) { return L"Folder"; }};
    nested.level = [&](std::size_t i) { ++visits[i]; return depths[i]; };
    nested.separator = [](std::size_t i) { return i == 2; };
    list->set_items(nested);
    tree.update_layout();
    visits.fill(0);
    require(place(4) == std::pair{1, 1} && place(8) == std::pair{1, 2} && place(6) == std::pair{2, 3},
        "Counting parents across known children missed a sibling");
    require(visits[3] == 1 && visits[9] == 1, "A parent query scanned a known branch again");
    visits.fill(0);
    require(place(1) == std::pair{1, 2} && place(3) == std::pair{1, 1} && place(5) == std::pair{2, 2} &&
        place(9) == std::pair{1, 1} && place(10) == std::pair{2, 2} && place(12) == std::pair{3, 3},
        "A child lost its position after counting the parents");
    require(list->go_to(9) && list->navigate({VK_LEFT, true}) && list->current() == 8 &&
        list->navigate({VK_LEFT, true}) && list->current() == 7 &&
        list->navigate({VK_LEFT, true}) && list->current() == 6 &&
        list->navigate({VK_LEFT, true}) && list->current() == 6,
        "Left did not use the parent at the nearest shallower level");
    require(std::ranges::all_of(visits, [](auto n) { return !n; }), "A cached position or parent read levels again");

    bool ask{};
    nested.level = [&](std::size_t i) {
        if (std::exchange(ask, false)) {
            require(place(8) == std::pair{1, 2}, "A nested position query missed a sibling");
        }
        return depths[i];
    };
    list->set_items(nested);
    tree.update_layout();
    ask = true;
    require(place(6) == std::pair{2, 3} && !ask && place(10) == std::pair{2, 2},
        "A nested position query left overlapping groups");

    // The only new siblings lie between two branches already counted. The
    // parent precedes both branches, and the whole span can now be skipped.
    wide.count = 6;
    wide.level = [&](std::size_t i) { ++levels; return std::array<std::size_t, 6>{0, 2, 1, 1, 2, 0}[i]; };
    for (bool reverse : {false, true}) {
        list->set_items(wide);
        tree.update_layout();
        require(place(1) == std::pair{1, 1} && place(4) == std::pair{1, 1}, "The leaves gained siblings");
        levels = 0;
        require(place(reverse ? 3 : 2) == std::pair{reverse ? 2 : 1, 2} && levels == 3,
            "A position query included a known branch in a run of siblings");
        levels = 0;
        require(list->go_to(3) && list->navigate({VK_LEFT, true}) && list->current() == 0 && !levels,
            "Left stopped at a known child instead of the parent");
        require(place(reverse ? 5 : 0) == std::pair{reverse ? 2 : 1, 2} && levels == 1,
            "A query from outside the group visited a known branch again");
    }

    // In a chain, querying every depth must not scan a succession of nested subtrees.
    wide.level = [&](std::size_t i) { ++levels; return i; };
    wide.count = 12;
    for (bool reverse : {false, true}) {
        list->set_items(wide);
        tree.update_layout();
        levels = 0;
        for (std::size_t i = 0; i < wide.count; ++i) {
            require(place(reverse ? wide.count - 1 - i : i) == std::pair{1, 1}, "A chain gained siblings");
        }
        require(levels == wide.count - 1, "Querying each depth revisited a known subtree");
    }

    // Changes of level can outnumber the rows in one block. Start in the middle.
    wide.count = 20000;
    wide.level = [&](std::size_t i) { ++levels; return i % 2; };
    list->replace_items(wide, 10000);
    tree.update_layout();
    levels = 0;
    require(place(10000) == std::pair{5001, 10000} && levels == wide.count - 1,
        "A parent count stopped at a block boundary");
    list->reveal(19999);
    tree.update_layout();
    levels = 0;
    require(place(19998) == std::pair{10000, 10000} && place(19999) == std::pair{1, 1} && !levels,
        "A child at the far end lost its cached position");

    // A million rows: the last knows its place without the others being read.
    std::size_t reads{};
    list->set_items({1000000, [&](std::size_t i) { ++reads; return std::to_wstring(i); }});
    tree.update_layout();
    require(list->request_focus(), "The list did not take the focus");
    tree.key({VK_END, true});
    tree.update_layout();
    require(place(999999) == std::pair{1000000, 1000000} && reads < 200, "A long list's last row misreported its place");
    return 0;
}

// A row with a check state is UI Automation's Toggle, which chooses it, and shows the state the
// owner gives it after each choice.
int checks(const testing::Options&) {
    bool wrap{};
    std::wstring replyKey = L"Ctrl+R";
    auto items = ui::Items::strings({L"Reply", L"Wrap lines"});
    items.checked = [&](std::size_t i) { return i == 1 ? std::optional<bool>{wrap} : std::nullopt; };
    items.accelerator = [&](std::size_t i) { return i == 0 ? replyKey : std::wstring{}; };
    auto list = std::make_shared<ui::List>(L"View", items, 32, 200);
    auto onActivate = list->on_activate([&](std::size_t i) { if (i == 1) { wrap = !wrap; } });
    ElementTree tree(list);
    tree.set_viewport({160, 200});
    tree.update_layout();
    const auto row = [&](std::size_t index) -> const Element& {
        for (const auto& child : list->children().front()->children().front()->children()) {
            if (child->bounds().y == list->row_bounds(index).y) { return *child; }
        }
        throw std::logic_error("The row is not realized");
    };
    require(!row(0).accessibility()->toggle && row(1).accessibility()->toggle && !row(1).accessibility()->toggle->on,
        "Rows did not report whether they can be checked");
    require(row(0).accessibility()->acceleratorKey == L"Ctrl+R" && row(1).accessibility()->acceleratorKey.empty(),
        "Rows did not report their accelerators");
    replyKey = L"Ctrl+Shift+R";
    list->refresh(0);
    require(row(0).accessibility()->acceleratorKey == L"Ctrl+Shift+R", "Refresh did not read the accelerator again");
    require(list->request_focus() && list->go_to(1), "Could not go to the checked row");
    tree.key({VK_RETURN, true});
    require(wrap && row(1).accessibility()->toggle->on, "Choosing the row did not show its new state");
    row(1).accessibility()->toggle->set(false);
    require(!wrap && !row(1).accessibility()->toggle->on, "UI Automation's Toggle did not choose the row");
    wrap = true;
    list->refresh(1);
    require(row(1).accessibility()->toggle->on, "Refresh did not read the check state again");
    // The owner may replace the rows while the choice is handled.
    auto replaced = list->on_activate([&](std::size_t) { list->set_items(ui::Items::strings({L"Other"})); });
    tree.key({VK_RETURN, true});
    require(list->items().count == 1, "Replacing the rows during a choice failed");
    return 0;
}

// A menu option that toggles in place leaves the menu open, showing its new state.
int stays_open(const testing::Options&) {
    bool wrap{};
    auto items = ui::Items::strings({L"Reply", L"Wrap lines", L"Delete"});
    items.checked = [&](std::size_t i) { return i == 1 ? std::optional<bool>{wrap} : std::nullopt; };
    items.staysOpen = [](std::size_t i) { return i == 1; };
    auto content = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
    {
        auto picker = std::make_shared<ui::Dropdown>(L"View", items, 20, 80);
        content->add(picker);
        ElementTree tree(std::make_shared<ui::PopupHost>(content));
        tree.set_viewport({180, 200});
        picker->set_selected(0);
        unsigned choices{};
        auto watch = picker->on_selection([&](ui::List::Index) { ++choices; });
        require(picker->open(), "The dropdown did not open");
        tree.update_layout();
        const auto box = picker->popup().viewport_bounds();
        for (unsigned click : {1u, 2u}) {
            for (auto kind : {PointerEvent::Kind::down, PointerEvent::Kind::up}) {
                tree.pointer({kind, {box.x + 8, box.y + 30}, PointerEvent::Button::left});
            }
            require(picker->expanded() && picker->selected() == 1 && choices == click, "A click did not choose exactly once");
        }
        picker->close();
        content->remove(*picker);
    }
    auto menu = std::make_shared<ui::Menu>(L"View", items, 20, 80);
    content->add(menu);
    auto host = std::make_shared<ui::PopupHost>(content);
    ElementTree tree(host);
    tree.set_viewport({180, 200});
    std::vector<std::size_t> chosen;
    auto watch = menu->on_selection([&](ui::List::Index i) {
        if (!i) { return; }
        chosen.push_back(*i);
        if (*i == 1) { wrap = !wrap; }
    });
    const auto toggled = [&] {
        for (const auto& row : menu->popup().children().front()->children().front()->children()) {
            if (row->accessibility()->name == L"Wrap lines") { return row->accessibility()->toggle && row->accessibility()->toggle->on; }
        }
        return false;
    };
    require(menu->open(), "The menu did not open");
    tree.update_layout();
    tree.key({VK_DOWN, true});
    tree.key({VK_RETURN, true});
    require(menu->expanded() && wrap && toggled(), "Choosing an option closed the menu or did not show its state");
    tree.key({VK_RETURN, true});
    require(menu->expanded() && !wrap && !toggled() && chosen == std::vector<std::size_t>{1, 1}, "Choosing the option again did not toggle it back");
    tree.key({VK_DOWN, true});
    tree.key({VK_RETURN, true});
    require(!menu->expanded() && chosen.back() == 2, "Choosing a command left the menu open");
    int commands{};
    auto command = std::make_shared<ui::Command>([&] { ++commands; });
    items.command = [command](std::size_t) { return command; };
    items.staysOpen = [&](std::size_t) { menu->set_items({}); return true; };
    menu->set_items(items);
    require(menu->open(), "Could not reopen the menu");
    tree.key({VK_RETURN, true});
    require(!menu->expanded() && !menu->selected() && chosen.size() == 3 && !commands,
        "A popup callback chose a row removed by the owner");
    return 0;
}

// A list can be a menu to UI Automation on its own, as in an application's popup menu; a
// dropdown's popup is a list.
int roles(const testing::Options&) {
    auto items = ui::Items::strings({L"Inbox", L"Projects", L"Website"});
    items.level = [](std::size_t i) { return i == 2 ? std::size_t{1} : std::size_t{0}; };
    items.expanded = [](std::size_t i) { return i == 1 ? std::optional<bool>{true} : std::nullopt; };
    auto menu = std::make_shared<ui::List>(L"Move to", items, 32, 120, ui::ListRole::menu);
    ElementTree tree(menu);
    tree.set_viewport({160, 120});
    tree.update_layout();
    require(menu->role() == ui::ListRole::menu && menu->accessibility()->controlType == UIA_MenuControlTypeId,
        "A menu list was not a Menu");
    const auto& rows = menu->children().front()->children().front()->children();
    require(rows.size() == 3 && std::ranges::all_of(rows, [](const auto& row) {
        return row->accessibility()->controlType == UIA_MenuItemControlTypeId && !row->accessibility()->expansion;
    }), "A menu list's rows were not plain MenuItems");
    require(rows[2]->accessibility()->level == 2, "A menu list's rows lost their levels");
    std::size_t expansions{};
    auto onExpand = menu->on_expand([&](std::size_t, bool) { ++expansions; });
    require(menu->request_focus() && menu->go_to(1), "Could not go to a menu row with children");
    tree.key({VK_LEFT, true});
    tree.key({VK_RIGHT, true});
    require(!expansions && menu->current() == 1, "Left or Right opened, folded or moved in a menu");
    menu->select(std::nullopt);
    // One click chooses in a menu; a list takes two.
    std::vector<std::size_t> chosen;
    auto onChosen = menu->on_activate([&](std::size_t i) { chosen.push_back(i); });
    tree.pointer({PointerEvent::Kind::down, {8, 40}, PointerEvent::Button::left});
    tree.pointer({PointerEvent::Kind::up, {8, 40}, PointerEvent::Button::left});
    require(chosen == std::vector<std::size_t>{1} && menu->selected() == 1, "One click did not choose a menu row");

    // In ListRole::menu, pointer movement keeps the active keyboard row in sync without fighting
    // stationary pointers during scrolling or redundant moves, and press-drag-release chooses the row
    // under the release.
    {
        auto disabledCmd = std::make_shared<ui::Command>([] {});
        disabledCmd->enabled.set(false);
        std::shared_ptr<ui::Button> row0Btn;
        int btnClicks{};
        auto mItems = ui::Items::strings({L"Zero", L"One", L"Disabled", L"", L"Four", L"Five", L"Six", L"Seven"});
        mItems.command = [&](std::size_t i) { return i == 2 ? disabledCmd : nullptr; };
        mItems.separator = [](std::size_t i) { return i == 3; };
        mItems.content = [&](std::size_t i) -> std::shared_ptr<Element> {
            if (i != 0) { return nullptr; }
            auto box = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::canvas});
            row0Btn = std::make_shared<ui::Button>(L"Sub", [&] { ++btnClicks; });
            row0Btn->set_preferred_size({40, 20});
            row0Btn->set_offset({100, 6});
            box->add(row0Btn);
            return box;
        };
        auto m = std::make_shared<ui::List>(L"Actions", mItems, 32, 160, ui::ListRole::menu);
        std::vector<std::size_t> picked;
        auto watchPick = m->on_activate([&](std::size_t i) { picked.push_back(i); });
        ElementTree mTree(m);
        mTree.set_viewport({160, 160});
        mTree.update_layout();
        require(m->request_focus() && !m->current(), "Menu should start with no current row");
        // Keyboard-opened menu (Home -> row 0): one move at a resting cursor over row 4 must not
        // steal the active row from Enter, while a second move to a new position tracks.
        require(mTree.key({VK_HOME, true}) && m->current() == 0, "Home did not select row 0");
        mTree.pointer({PointerEvent::Kind::move, {20, 115}}); // resting pointer over row 4 (32*3 + 9 = 105..137)
        require(m->current() == 0 && m->selected() == 0, "Initial resting move stole keyboard menu row");
        require(mTree.key({VK_RETURN, true}) && picked == std::vector<std::size_t>{0},
            "Enter after a resting move did not choose row 0");
        picked.clear();
        mTree.pointer({PointerEvent::Kind::move, {21, 115}}); // real movement onto row 4
        require(m->current() == 4 && m->selected() == 4, "Moving pointer in a menu did not set the active row");
        // Replacing items while hovered (as in a filtered menu) keeps the resting pointer position
        // so a repeat move at that point does not hijack go_to(0), while real movement tracks.
        m->set_items(mItems);
        m->go_to(0);
        mTree.update_layout();
        mTree.pointer({PointerEvent::Kind::move, {21, 115}});
        require(m->current() == 0, "Synthetic move after set_items while hovered stole go_to(0)");
        mTree.pointer({PointerEvent::Kind::move, {22, 115}});
        require(m->current() == 4 && m->selected() == 4, "Real move after set_items did not track");
        // Redundant move at the exact same position does not override subsequent Down navigation.
        require(mTree.key({VK_DOWN, true}) && m->current() == 5 && m->selected() == 5,
            "Down after hovering row 4 did not advance to row 5");
        mTree.pointer({PointerEvent::Kind::move, {22, 115}});
        require(m->current() == 5, "Stationary move at same point overrode keyboard row");
        // Moving from row 1 -> Up -> separator (or disabled row) -> back to exact same point on row 1 re-syncs.
        mTree.pointer({PointerEvent::Kind::move, {20, 40}}); // row 1
        require(m->current() == 1, "Moving onto row 1 did not set current");
        require(mTree.key({VK_UP, true}) && m->current() == 0, "Up from row 1 did not move to row 0");
        mTree.pointer({PointerEvent::Kind::move, {20, 100}}); // separator row 3
        mTree.pointer({PointerEvent::Kind::move, {20, 40}});  // back to exact point on row 1
        require(m->current() == 1, "Returning from a separator to the same point on row 1 did not re-sync");
        require(mTree.key({VK_UP, true}) && m->current() == 0, "Up from row 1 again");
        mTree.pointer({PointerEvent::Kind::move, {20, 75}});  // disabled row 2
        mTree.pointer({PointerEvent::Kind::move, {20, 40}});  // back to exact point on row 1
        require(m->current() == 1, "Returning from a disabled row to the same point on row 1 did not re-sync");
        // Wheel scrolling under a stationary pointer must not snap current back to the hovered row.
        mTree.pointer({PointerEvent::Kind::move, {20, 115}});
        require(mTree.key({VK_DOWN, true}) && m->current() == 5, "Advance to row 5 before wheel");
        mTree.pointer({PointerEvent::Kind::wheel, {20, 115}, {}, -1});
        mTree.update_layout();
        require(m->current() == 5, "Wheel scroll hijacked menu keyboard row under stationary pointer");
        // Real pointer movement (1 DIP) re-syncs to the row currently under the pointer.
        const auto under = m->index_at({21, 115});
        require(under.has_value() && *under != 5, "Expected scrolled menu to expose a different row under pointer");
        mTree.pointer({PointerEvent::Kind::move, {21, 115}});
        require(m->current() == *under && m->selected() == *under, "Moving pointer did not re-sync menu row");

        // Press on row 1 and release on row 5 (both direct and with intermediate moves) chooses row 5.
        m->set_scroll_offset(0);
        mTree.update_layout();
        const float row5Y = m->row_bounds(5).y + 10;
        mTree.pointer({PointerEvent::Kind::down, {20, 40}, PointerEvent::Button::left});
        mTree.pointer({PointerEvent::Kind::up, {20, row5Y}, PointerEvent::Button::left});
        require(picked == std::vector<std::size_t>{5} && m->current() == 5,
            "Press on row 1 and direct release on row 5 did not choose row 5");
        // Press on row 1, drag over row 4, disabled row 2, separator row 3, outside, then release -> no choice.
        mTree.pointer({PointerEvent::Kind::down, {20, 40}, PointerEvent::Button::left});
        mTree.pointer({PointerEvent::Kind::move, {20, 115}});
        require(m->current() == 4, "Dragging across menu rows did not track current row");
        mTree.pointer({PointerEvent::Kind::move, {20, 75}}); // disabled row 2
        mTree.pointer({PointerEvent::Kind::up, {20, 75}, PointerEvent::Button::left});
        require(picked.size() == 1, "Releasing menu drag over a disabled row activated it");
        mTree.pointer({PointerEvent::Kind::down, {20, 40}, PointerEvent::Button::left});
        mTree.pointer({PointerEvent::Kind::up, {20, 100}, PointerEvent::Button::left}); // separator row 3 (96..105)
        require(picked.size() == 1, "Releasing menu drag over a separator activated it");
        mTree.pointer({PointerEvent::Kind::down, {20, 40}, PointerEvent::Button::left});
        mTree.pointer({PointerEvent::Kind::up, {20, 200}, PointerEvent::Button::left}); // outside menu
        require(picked.size() == 1, "Releasing menu drag outside the menu activated a row");

        // Captured menu releases over a clipped or sibling-covered row must not activate it.
        {
            auto host = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::overlay});
            auto clipWrap = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::overlay});
            auto clippedMenu = std::make_shared<ui::List>(L"Clipped", mItems, 32, 160, ui::ListRole::menu);
            std::vector<std::size_t> obsPicked;
            auto obsWatch = clippedMenu->on_activate([&](std::size_t i) { obsPicked.push_back(i); });
            clipWrap->add(clippedMenu);
            clipWrap->set_clip(layout::Rect{0, 0, 160, 80}); // clips row 4 (y=105..137)
            auto cover = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::canvas});
            cover->set_z_index(10);
            auto blocker = std::make_shared<Element>();
            blocker->set_preferred_size({160, 40});
            blocker->set_offset({0, 32}); // covers row 1 (y=32..64)
            cover->set_hit_testable(false);
            cover->add(blocker);
            host->add(clipWrap);
            host->add(cover);
            ElementTree obsTree(host);
            obsTree.set_viewport({160, 160});
            obsTree.update_layout();
            // Press on visible row 0, drag/release over ancestor-clipped row 4 -> no activation.
            obsTree.pointer({PointerEvent::Kind::down, {20, 10}, PointerEvent::Button::left});
            obsTree.pointer({PointerEvent::Kind::move, {20, 115}});
            obsTree.pointer({PointerEvent::Kind::up, {20, 115}, PointerEvent::Button::left});
            require(obsPicked.empty() && clippedMenu->current() == 0,
                "Captured menu release activated an ancestor-clipped row");
            // Press on visible row 0, drag/release over sibling-covered row 1 -> no activation.
            obsTree.pointer({PointerEvent::Kind::down, {20, 10}, PointerEvent::Button::left});
            obsTree.pointer({PointerEvent::Kind::move, {20, 40}});
            obsTree.pointer({PointerEvent::Kind::up, {20, 40}, PointerEvent::Button::left});
            require(obsPicked.empty() && clippedMenu->current() == 0,
                "Captured menu release activated a row covered by a higher-z sibling");
        }

        // Dragging a child button inside row 0 must not hijack the menu highlight onto row 4.
        m->select(0);
        mTree.update_layout();
        mTree.pointer({PointerEvent::Kind::down, {110, 12}, PointerEvent::Button::left});
        mTree.pointer({PointerEvent::Kind::move, {110, 115}});
        mTree.pointer({PointerEvent::Kind::up, {110, 115}, PointerEvent::Button::left});
        require(m->current() == 0 && picked.size() == 1 && btnClicks == 0,
            "Dragging a child control inside a menu row hijacked the menu highlight or activated a row");

        // Replacing items during an active menu press cancels capture and activation cleanly.
        mTree.pointer({PointerEvent::Kind::down, {20, 40}, PointerEvent::Button::left});
        m->set_items(ui::Items::strings({L"Fresh A", L"Fresh B"}));
        mTree.update_layout();
        mTree.pointer({PointerEvent::Kind::up, {20, 40}, PointerEvent::Button::left});
        require(picked.size() == 1, "Replacing menu items during a press still activated on release");

        // Opening with the pointer resting over a disabled row, then moving directly onto an
        // enabled row must recognize that first move onto the enabled row as real movement.
        {
            auto disMenu = std::make_shared<ui::List>(L"DisStart", mItems, 32, 160, ui::ListRole::menu);
            ElementTree disTree(disMenu);
            disTree.set_viewport({160, 160});
            disTree.update_layout();
            require(disMenu->request_focus() && disTree.key({VK_HOME, true}) && disMenu->current() == 0,
                "Seed menu with row 0 active");
            disTree.pointer({PointerEvent::Kind::move, {20, 75}}); // resting over disabled row 2
            require(disMenu->current() == 0, "Resting pointer over disabled row changed current");
            disTree.pointer({PointerEvent::Kind::move, {20, 40}}); // real move directly onto enabled row 1
            require(disMenu->current() == 1 && disMenu->selected() == 1,
                "First real move from a disabled row onto an enabled row was ignored");
        }

        // Resting on a disabled row, scrolling an enabled row under the cursor via keyboard
        // navigation, and repeating the identical move must not steal current from the keyboard.
        {
            ui::Items longItems{20, [](std::size_t i) { return L"Row " + std::to_wstring(i); }};
            longItems.command = [&](std::size_t i) { return i == 2 ? disabledCmd : nullptr; };
            auto longMenu = std::make_shared<ui::List>(L"LongDis", longItems, 32, 160, ui::ListRole::menu);
            ElementTree longTree(longMenu);
            longTree.set_viewport({160, 160});
            longTree.update_layout();
            require(longMenu->request_focus(), "Focus long scrolled menu");
            longTree.pointer({PointerEvent::Kind::move, {20, 40}}); // initial resting move over row 1
            longTree.pointer({PointerEvent::Kind::move, {21, 40}}); // hover row 1
            require(longMenu->current() == 1, "Hover row 1 in long menu");
            longTree.pointer({PointerEvent::Kind::move, {20, 75}}); // move onto disabled row 2
            longTree.pointer({PointerEvent::Kind::move, {22, 75}}); // move slightly within disabled row 2
            for (int step = 0; step < 5; ++step) {
                require(longTree.key({VK_DOWN, true}), "Down in long menu");
            }
            longTree.update_layout();
            require(longMenu->current() == 7 && longMenu->index_at({22, 75}) == 5,
                "Expected enabled row 5 under resting pointer after scrolling to row 7");
            longTree.pointer({PointerEvent::Kind::move, {22, 75}}); // repeated stationary move
            require(longMenu->current() == 7 && longMenu->selected() == 7,
                "Repeated move after scrolling an enabled row under a disabled-row resting cursor stole current");
        }

        // Scrolled menus at fractional DPI scales must never treat an identical repeated move
        // as real movement due to coordinate rounding, and clicks / drag-releases on exact
        // row boundaries must never be silently dropped when float layout and double math differ.
        {
            ui::Items longItems{20, [](std::size_t i) { return L"Row " + std::to_wstring(i); }};
            auto wrap = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::canvas});
            auto fracMenu = std::make_shared<ui::List>(L"Frac", longItems, 32, 248, ui::ListRole::menu);
            std::vector<std::size_t> fracPicked;
            auto watchFrac = fracMenu->on_activate([&](std::size_t i) { fracPicked.push_back(i); });
            fracMenu->set_preferred_size({160, 248});
            fracMenu->set_offset({0, 6});
            wrap->add(fracMenu);
            ElementTree fracTree(wrap);
            fracTree.set_viewport({160, 260});
            fracTree.update_layout();
            require(fracMenu->request_focus(), "Focus fractional scrolled menu");
            for (const double scroll : {48.0, 12.8}) {
                fracMenu->set_scroll_offset(scroll);
                fracTree.update_layout();
                for (const float scale : {1.25f, 1.5f, 1.75f, 2.0f}) {
                    const int maxPx = static_cast<int>(248 * scale);
                    const float x = 20.0f / scale;
                    for (int px = 1; px < maxPx; ++px) {
                        const float y = 6.0f + static_cast<float>(px) / scale;
                        fracTree.pointer({PointerEvent::Kind::move, {x, y}});
                        const auto before = fracMenu->current();
                        fracTree.key({VK_DOWN, true});
                        const auto afterDown = fracMenu->current();
                        require(afterDown.has_value() && afterDown != before, "Down did not advance in scrolled menu");
                        fracTree.pointer({PointerEvent::Kind::move, {x, y}});
                        require(fracMenu->current() == afterDown,
                            "Repeated identical move in a scrolled fractional-DPI menu stole keyboard row");
                        fracMenu->set_scroll_offset(scroll);
                        fracTree.update_layout();
                        // Direct click at exact fractional pixel must always activate the hit row.
                        fracPicked.clear();
                        fracTree.pointer({PointerEvent::Kind::down, {x, y}, PointerEvent::Button::left});
                        const auto pressedRow = fracMenu->current();
                        fracTree.pointer({PointerEvent::Kind::up, {x, y}, PointerEvent::Button::left});
                        require(pressedRow.has_value() && fracPicked == std::vector<std::size_t>{*pressedRow},
                            "Direct click at a fractional-DPI row boundary silently failed to activate");
                        // Press on top row, drag-release onto exact fractional pixel must also activate.
                        fracPicked.clear();
                        fracTree.pointer({PointerEvent::Kind::down, {x, 12.0f}, PointerEvent::Button::left});
                        fracTree.pointer({PointerEvent::Kind::move, {x, y}});
                        const auto draggedRow = fracMenu->current();
                        fracTree.pointer({PointerEvent::Kind::up, {x, y}, PointerEvent::Button::left});
                        require(draggedRow.has_value() && fracPicked == std::vector<std::size_t>{*draggedRow},
                            "Drag-release at a fractional-DPI row boundary silently failed to activate");
                        fracMenu->set_scroll_offset(scroll);
                        fracTree.update_layout();
                    }
                }
            }
        }

        // A nested pointer move dispatched from on_hover_changed(true) during a captured menu
        // release must not activate the nested move's row (and must still release capture cleanly).
        {
            struct HoverRelay final : Element {
                std::function<void()> onEnter;
                void on_hover_changed(bool inside) override {
                    if (inside && onEnter) { if (auto once = std::exchange(onEnter, {})) { once(); } }
                }
            };
            ElementTree* nestedTree{};
            bool relayed{};
            auto nestedItems = ui::Items::strings({L"First", L"Second", L"Third"});
            nestedItems.content = [&](std::size_t i) -> std::shared_ptr<Element> {
                if (i != 1) { return nullptr; }
                auto relay = std::make_shared<HoverRelay>();
                relay->onEnter = [&] {
                    relayed = true;
                    nestedTree->pointer({PointerEvent::Kind::move, {20, 80}}); // row 2 (y=64..96)
                };
                return relay;
            };
            auto nestedMenu = std::make_shared<ui::List>(L"NestedMenu", std::move(nestedItems),
                32, 160, ui::ListRole::menu);
            std::vector<std::size_t> nestedPicked;
            auto watchNested = nestedMenu->on_activate([&](std::size_t i) { nestedPicked.push_back(i); });
            ElementTree tree(nestedMenu);
            nestedTree = &tree;
            tree.set_viewport({160, 160});
            tree.update_layout();
            // Press row 0, release over row 1 -> row 1's enter callback moves hover onto row 2.
            tree.pointer({PointerEvent::Kind::down, {20, 16}, PointerEvent::Button::left});
            tree.pointer({PointerEvent::Kind::up, {20, 48}, PointerEvent::Button::left});
            require(relayed && nestedPicked.empty(),
                "Nested pointer move during captured menu release activated the wrong row");
            // Capture was released cleanly: a follow-up stray up over row 2 must not activate either.
            tree.pointer({PointerEvent::Kind::up, {20, 80}, PointerEvent::Button::left});
            require(nestedPicked.empty(), "Superseded menu release left capture stuck");
        }
    }

    auto list = std::make_shared<ui::List>(L"Folders", ui::Items::strings({L"Inbox", L"Sent"}), 32, 120);
    std::size_t opened{};
    auto onOpened = list->on_activate([&](std::size_t) { ++opened; });
    ElementTree listTree(list);
    listTree.set_viewport({160, 120});
    listTree.update_layout();
    listTree.pointer({PointerEvent::Kind::down, {8, 40}, PointerEvent::Button::left});
    listTree.pointer({PointerEvent::Kind::up, {8, 40}, PointerEvent::Button::left});
    require(!opened && list->selected() == 1, "One click activated a list row");
    // Type-ahead passes rows whose command is disabled, as the arrows do.
    auto unavailable = std::make_shared<ui::Command>([] {});
    unavailable->enabled.set(false);
    auto commands = ui::Items::strings({L"Archive", L"Answer", L"Assign"});
    commands.command = [&](std::size_t i) { return i == 1 ? unavailable : nullptr; };
    list->set_items(commands);
    listTree.update_layout();
    list->select(0);
    require(list->request_focus(), "The list did not take the focus");
    listTree.text_input(L"a");
    require(list->selected() == 2, "Type-ahead landed on a disabled row");
    // Enter held down chooses once.
    require(list->request_focus(), "The list did not take the focus");
    listTree.key({VK_RETURN, true});
    require(listTree.key({VK_RETURN, true, false, false, false, 1L << 30}) && opened == 1, "A repeated Enter chose again");
    auto plain = std::make_shared<ui::List>(L"Folders", items);
    require(plain->role() == ui::ListRole::list && plain->accessibility()->controlType == UIA_TreeControlTypeId,
        "A list with levels was not a Tree");
    auto dropdown = std::make_shared<ui::Dropdown>(L"Sort", ui::Items::strings({L"Date"}));
    require(dropdown->popup().role() == ui::ListRole::list && dropdown->popup().accessibility()->controlType == UIA_ListControlTypeId,
        "A dropdown's popup was not a List");
    return 0;
}

// A scroll view says where it is scrolled to after each layout that changed it, however it moved.
int scrolled(const testing::Options&) {
    for (auto axis : {layout::Axis::vertical, layout::Axis::horizontal}) {
        auto padded = std::make_shared<ui::ScrollView>(L"Page", axis, 100);
        padded->set_layout({.kind = ElementLayout::Kind::scroll, .axis = axis, .padding = {10, 10, 10, 10}});
        auto body = std::make_shared<Element>();
        body->set_preferred_size({900, 900});
        padded->set_content(body);
        float viewport{};
        auto watch = padded->on_scroll([&](const auto& p) { viewport = p.viewport; });
        ElementTree tree(padded);
        tree.set_viewport({100, 100});
        tree.update_layout();
        require(padded->request_focus(), "A padded scroller could not take focus");
        tree.key({VK_NEXT, true});
        require(viewport == 80 && padded->scroll_offset() == 80, "Paging included the padding");
        const bool vertical = axis == layout::Axis::vertical;
        require(tree.hit_test(vertical ? layout::Point{85, 50} : layout::Point{50, 85}) == body.get(),
            "The scrollbar moved over content reserved by the padding");
        require(tree.hit_test(vertical ? layout::Point{95, 50} : layout::Point{50, 95}) == padded.get(),
            "The scrollbar missed its outer edge");
    }
    using Position = ui::ScrollView::ScrollPosition;
    auto view = std::make_shared<ui::ScrollView>(L"Messages", layout::Axis::vertical, 100);
    auto content = std::make_shared<Element>();
    content->set_preferred_size({96, 400});
    view->set_content(content);
    std::vector<Position> seen;
    auto watch = view->on_scroll([&](const Position& p) { seen.push_back(p); });
    ElementTree tree(view);
    tree.set_viewport({96, 100});
    tree.update_layout();
    require(seen == std::vector<Position>{{0, 300, 100}}, "The first layout did not report the position");
    view->set_scroll_offset(50);
    tree.update_layout();
    require(seen.back() == Position{50, 300, 100}, "Scrolling did not report the new offset");
    tree.pointer({PointerEvent::Kind::wheel, {40, 50}, {}, -1});
    tree.update_layout();
    require(seen.back() == Position{98, 300, 100}, "The wheel did not report the new offset");
    const auto count = seen.size();
    tree.update_layout();
    tree.update_layout();
    require(seen.size() == count, "A layout that changed nothing reported a position");
    content->set_preferred_size({96, 150});
    tree.update_layout();
    require(seen.back() == Position{50, 50, 100}, "Content that shrank did not report the clamped offset");
    // A handler that scrolls once more is told again.
    bool snapped{};
    auto snap = view->on_scroll([&](const Position& p) {
        if (!snapped && p.offset != 0) { snapped = true; view->set_scroll_offset(0); }
    });
    view->set_scroll_offset(20);
    const auto before = seen.size();
    tree.update_layout();
    require(snapped && seen.size() == before + 2 && seen.back().offset == 0, "A handler's own scroll was not reported");
    // A list reports after realizing the rows it scrolled to.
    auto list = std::make_shared<ui::List>(L"Rows", ui::Items::strings(std::vector<std::wstring>(40, L"Row")), 20, 100);
    ElementTree listTree(list);
    listTree.set_viewport({96, 100});
    listTree.update_layout();
    std::optional<std::size_t> top;
    auto onList = list->on_scroll([&](const Position&) { top = list->index_at({8, 1}); });
    list->set_scroll_offset(200);
    listTree.update_layout();
    require(top == std::optional<std::size_t>{10} && list->realized_count() >= 5, "A list reported before its rows moved");
    using Range = ui::List::RowRange;
    std::vector<Range> ranges;
    auto visible = list->on_visible_rows_changed([&](Range r) {
        require(list->visible_rows() == r, "Visible range was published before layout");
        ranges.push_back(r);
    });
    require(list->visible_rows() == Range{10, 15}, "Exact lower edge included a hidden row");
    list->set_scroll_offset(201);
    listTree.update_layout();
    list->set_scroll_offset(202);
    listTree.update_layout();
    require(ranges == std::vector<Range>{{10, 16}}, "Partly visible rows or duplicate notification");
    auto changedHeights = list->items();
    changedHeights.height = [](std::size_t i) { return i % 2 == 0 ? 30.f : 10.f; };
    list->set_scroll_offset(225);
    listTree.update_layout();
    list->replace_items(std::move(changedHeights), {});
    listTree.update_layout();
    require(ranges.back() == Range{10, 17} && list->scroll_offset() == 225, "Changed heights at the same offset");
    list->set_items({});
    listTree.update_layout();
    require(ranges.back() == Range{} && list->visible_rows() == Range{}, "Empty list retained a visible row");
    return 0;
}

// A list without a window applies the destination immediately. Its geometry, realization
// and input still follow the same rules as at the end of a compositor transition.
int disclosure(const testing::Options&) {
    ui::Items items{10000, [](std::size_t i) { return std::to_wstring(i); }};
    items.height = [](std::size_t i) { return i % 2 ? 20.f : 30.f; };
    auto list = std::make_shared<ui::List>(L"Rows", items);
    ElementTree tree(list);
    tree.set_viewport({180, 150});
    tree.update_layout();
    const auto before = list->row_bounds(9990).y;
    int completions{};
    list->animate_rows({2, 9990}, false, std::chrono::milliseconds{240}, [&](bool done) { completions += done; });
    tree.update_layout();
    require(completions == 1 && list->row_bounds(9990).y == 50 && list->row_bounds(2).height == 0, "Closed range geometry");
    require(list->index_at({5, 49}) == 1 && list->index_at({5, 50}) == 9990, "Hit a folded row");
    require(list->realized_count() < 10, "Realized the hidden range between visible rows");
    list->animate_rows({2, 9990}, true, std::chrono::milliseconds{0}, [&](bool done) { completions += done; });
    tree.update_layout();
    require(completions == 2 && list->index_at({5, 50}) == 2 && list->row_bounds(9990).y == before, "Reopened range geometry");
    list->end_row_animation();
    list->set_items(ui::Items::strings({L"New"}));
    tree.update_layout();
    require(list->row_bounds(0).height == 32 && list->realized_count() == 1, "Replacement inherited a clip");

    // Near the end of a variable-height list with a large folded range, adding the hidden extent
    // back can round up to the total height; hit testing and height updates must stay in bounds.
    constexpr std::size_t count = 1001;
    std::vector<float> heights(count, 1000.f);
    heights.back() = 100.f;
    ui::Items variable{count, [](std::size_t i) { return std::to_wstring(i); }};
    variable.height = [&](std::size_t i) { return heights[i]; };
    auto clamped = std::make_shared<ui::List>(L"Clamped", variable, 32, 0);
    ElementTree clampedTree(clamped);
    clampedTree.set_viewport({200, 1e-11f});
    clampedTree.update_layout();
    clamped->animate_rows({0, count - 1}, false, std::chrono::milliseconds{0}, {});
    clampedTree.update_layout();
    clamped->set_scroll_offset(clamped->scroll_limit());
    clampedTree.update_layout();
    require(clamped->index_at({10, 0}) == count - 1, "Variable-height index_at returned an out-of-bounds index");
    heights.back() = 120.f;
    require(clamped->refresh_heights({count - 1, count}), "refresh_heights failed near the folded end");
    return 0;
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {{"behaviour", behaviour}, {"virtualization", virtualization}, {"popup", popup}, {"choices", choices},
        {"scrolled", scrolled}, {"multiselect", multiselect},
        {"separators", separators}, {"positions", positions}, {"checks", checks}, {"stays-open", stays_open}, {"roles", roles},
        {"style", style}, {"scrollbar", scrollbar}, {"context", context}, {"heights", heights},
        {"current", current}, {"tree", tree}, {"replace", replace}, {"disclosure", disclosure},
        {"content", content}, {"progress", progress}});
}
