#include <composia/Controls.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <stdexcept>

using namespace composia;
namespace ui = composia::controls;

namespace {
struct Reads { std::size_t heights{}, separators{}, labels{}; };

template<class Run, class Check>
void measure(const char* name, Reads& reads, Run run, Check check) {
    using Clock = std::chrono::steady_clock;
    std::array<double, 200> times;
    Reads total;
    for (int i = -4; i < static_cast<int>(times.size()); ++i) {
        reads = {};
        const auto start = Clock::now();
        run();
        const auto elapsed = Clock::now() - start;
        if (!check()) { throw std::runtime_error(name); }
        if (i < 0) { continue; }
        times[i] = std::chrono::duration<double, std::micro>(elapsed).count();
        total.heights += reads.heights;
        total.separators += reads.separators;
        total.labels += reads.labels;
    }
    std::ranges::sort(times);
    const auto percentile = [&](int p) { return times[times.size() * p / 100 - 1]; };
    std::printf("%s,%zu,%.3f,%.3f,%.3f,%zu,%zu,%zu\n", name, times.size(),
        percentile(50), percentile(95), percentile(99), total.heights, total.separators, total.labels);
}
}

int main() try {
    // Start inside a group, with ten full messages in view and the preview just above it.
    constexpr std::size_t first = 500'010;
    constexpr float offset = 10'000 * (24 + 49 * 72) + 24 + 9 * 72;
    float preview = 72;
    Reads reads;
    ui::Items items{1'000'000, [&](std::size_t i) { ++reads.labels; return std::to_wstring(i); }};
    items.separator = [&](std::size_t i) { ++reads.separators; return i % 50 == 0; };
    items.height = [&](std::size_t i) {
        ++reads.heights;
        return i == first - 1 ? preview : i % 50 == 0 ? 24.f : 72.f;
    };
    auto list = std::make_shared<ui::List>(L"Inbox", ui::Items{}, 72, 720, ui::ListRole::list, ui::ListSelection::multiple);
    ElementTree tree(list);
    tree.set_viewport({380, 720});
    list->set_scroll_offset(offset);
    const auto visible = [&](std::size_t row, std::size_t count = 10) {
        return list->visible_rows() == ui::List::RowRange{row, row + count} && list->index_at({8, 1}) == row;
    };
    std::puts("operation,samples,p50_us,p95_us,p99_us,height_reads,separator_reads,label_reads");
    auto grouped = items;
    grouped.height = {};
    measure("replace_separators", reads, [&] {
        list->replace_items(grouped, {});
        tree.update_layout();
    }, [&] {
        return !reads.heights && reads.separators == items.count && list->row_bounds(0).height == ui::List::separatorHeight &&
               list->row_bounds(1).height == 72 && list->realized_count() <= 12;
    });
    list->set_scroll_offset(offset);
    measure("replace", reads, [&] {
        list->replace_items(items, first);
        tree.update_layout();
    }, [&] {
        return visible(first) && list->realized_count() == 10 && reads.labels == 10 &&
               reads.heights == items.count && reads.separators == items.count;
    });
    if (!list->request_focus()) { throw std::runtime_error("focus"); }
    measure("refresh_height", reads, [&] {
        preview = preview == 72 ? 96.f : 72.f;
        list->refresh_heights({first - 1, first});
        tree.update_layout();
    }, [&] {
        return reads.heights == 1 && !reads.separators && !reads.labels && visible(first) &&
               list->row_bounds(first - 1).height == preview && list->scroll_offset() == offset + (preview - 72);
    });
    bool down{};
    measure("scroll", reads, [&] {
        down = !down;
        list->set_scroll_offset(offset + (down ? 72 : 0));
        tree.update_layout();
    }, [&] { return visible(first + down) && !reads.heights && !reads.separators; });
    measure("keyboard", reads, [&] {
        down = !down;
        tree.key({static_cast<unsigned>(down ? VK_DOWN : VK_UP), true});
        tree.update_layout();
    }, [&] {
        return list->focused() && list->current() == first + down && list->selected() == first + down && visible(first);
    });
    bool compact{};
    measure("resize", reads, [&] {
        compact = !compact;
        tree.set_viewport(compact ? layout::Size{320, 576} : layout::Size{380, 720});
        tree.update_layout();
    }, [&] { return visible(first, compact ? 8 : 10) && list->focused(); });
    layout::Point at{8, 12};
    measure("pointer", reads, [&] {
        at.y = at.y == 12 ? 660.f : 12.f;
        tree.pointer({PointerEvent::Kind::move, at});
    }, [&] {
        auto* hit = tree.hit_test(at);
        return hit && hit->hovered() && list->index_at(at) == first + (at.y == 12 ? 0 : 9);
    });
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "Interaction benchmark failed during %s\n", error.what());
    return 1;
}
