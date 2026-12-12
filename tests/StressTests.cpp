#include <composia/Controls.hpp>
#include "support/TestSupport.hpp"
#include <random>

using namespace composia;
using testing::require;
namespace ui = composia::controls;

namespace {
void elements(std::minstd_rand& random) {
    struct Cell final : Element {
        bool removeOnEntry{};
        void on_hover_changed(bool inside) override {
            if (inside == removeOnEntry) { parent()->remove(*this); }
        }
    };
    auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
    auto spacer = std::make_shared<Element>();
    root->add(spacer);
    ElementTree tree(root);
    tree.set_viewport({80, 100});
    for (int i = 0; i < 100'000; ++i) {
        const float gap = 1 + static_cast<float>(random() % 40);
        const float height = 1 + static_cast<float>(random() % 50);
        const auto index = random() % 2;
        const bool removeOnEntry = random() % 2 != 0;
        spacer->set_preferred_size({80, gap});
        auto cell = std::make_shared<Cell>();
        cell->removeOnEntry = removeOnEntry;
        cell->set_focusable(true);
        cell->set_preferred_size({80, height});
        std::weak_ptr<Cell> live = cell;
        root->insert(index, std::move(cell));
        const layout::Point at{10, (index ? gap : 0) + height / 2};
        require(tree.hit_test(at) == live.lock().get(), "Stack hit missed the inserted cell");
        tree.pointer({PointerEvent::Kind::down, at, PointerEvent::Button::left});
        require(root->hovered() && live.expired() == removeOnEntry && tree.focused() == live.lock().get(),
            "Entry left an unexpected cell, focus or hover");
        tree.pointer_leave();
        require(live.expired() && root->children().size() == 1 && !root->hovered() && !tree.focused(),
            "Leaving retained a cell or its input state");
    }
}

void signals() {
    Signal<> signal;
    Connection listener;
    for (int i = 0; i < 10'000; ++i) {
        auto calls = std::make_shared<int>();
        std::weak_ptr<int> live = calls;
        listener = signal.connect([&, calls] {
            if (++*calls == 100) { listener.disconnect(); }
        });
        calls.reset();
        for (int n = 0; n < 100; ++n) { signal.emit(); }
        require(live.expired() && !signal.connected(), "Self-disconnect retained a listener");
    }
}

void lists(std::minstd_rand& random) {
    std::weak_ptr<Element> content;
    ui::Items items{0, [](std::size_t i) { return std::to_wstring(i); }};
    items.content = [&](std::size_t) {
        auto cell = std::make_shared<Element>();
        content = cell;
        return cell;
    };
    auto list = std::make_shared<ui::List>(L"Rows", items, 20);
    ElementTree tree(list);
    tree.set_viewport({120, 80});
    require(list->request_focus(), "List focus failed");
    for (int i = 0; i < 10'000; ++i) {
        const auto previous = content;
        items.count = 10 + random() % 40;
        const auto selected = random() % items.count;
        list->replace_items(items, selected);
        const auto start = random() % (items.count - 3);
        list->set_scroll_offset(static_cast<float>(start * 20));
        (void)tree.take_dirty_bounds();
        require(previous.expired() && !content.expired() && list->focused() && list->current() == selected,
            "Replacing rows leaked old content or lost focus");
        require(list->visible_rows() == ui::List::RowRange{start, start + 4} && list->realized_count() <= 5 &&
            list->index_at({8, 79}) == start + 3 && !tree.take_dirty_bounds(),
            "List bounds, realization count or damage did not settle");
    }
}

int lifetime(const testing::Options&) {
    std::minstd_rand random{1729};
    elements(random);
    signals();
    lists(random);
    return 0;
}
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {{"lifetime", lifetime}});
}
