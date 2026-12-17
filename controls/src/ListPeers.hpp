#pragma once
#include <composia/List.hpp>
#include <climits>
#include <map>
#include <optional>
#include <span>
#include <type_traits>
#include <vector>

namespace composia::controls {

// A query stops at a shallower row on either side. Every group in between
// is complete, so count the children too while their levels are at hand.
class List::Peers {
public:
    struct Run {
        std::size_t first;
        // During discovery, then while counting siblings, then for navigation.
        union {
            std::size_t depth;
            Run* previous;
            std::size_t parent;   // One past the parent, or zero if there is none.
        };
        int before{}, size{};   // A separator has size -1.
    };
    const Run* find(std::size_t row) const {
        auto it = blocks_.upper_bound(row);
        if (it == blocks_.begin()) { return nullptr; }
        const auto& block = std::prev(it)->second;
        if (row >= block.end) { return nullptr; }
        if (block.runs.empty()) { return &block.single; }
        return &*std::prev(std::ranges::upper_bound(block.runs, row, {}, &Run::first));
    }

    bool discover(List& list, std::size_t index, std::size_t depth) {
        const auto read = list.items_.level;
        const auto alive = list.alive_;
        const auto count = list.items_.count;
        const auto version = blocks_.size();
        const auto next = blocks_.upper_bound(index);
        const auto& separators = list.separators_;
        std::optional<Blocks> pending;
        RowRange span{index, index + 1};
        // Keep the run containing the query separate. If it is the only new
        // run, its length gives the count and the whole span gives the parent.
        auto middle = span;
        const auto scan = [&](auto backwards) {
            const auto* living = alive.get();
            const auto generation = list.generation_;
            const auto level = depth;
            auto block = next;
            const auto origin = backwards ? index : index + 1;
            auto edge = origin, start = edge, blockEnd = edge;
            std::vector<Run> runs;
            auto lastDepth = level;
            bool lastSeparator{};
            const auto finish = [&] {
                if (runs.empty()) { return; }
                if (backwards) { std::ranges::reverse(runs); }
                if (!pending) { pending.emplace(); }
                const auto hint = backwards ? pending->begin() : pending->end();
                auto& entry = pending->try_emplace(hint, runs.front().first)->second;
                entry.end = backwards ? blockEnd : edge;
                if (runs.size() == 1) { entry.single = runs.front(); }
                else { entry.runs = std::move(runs); }
                runs.clear();
                blockEnd = edge;
            };
            const auto record = [&] {
                if (start == edge) { return; }
                if (start == origin && lastDepth == level && !lastSeparator) {
                    (backwards ? middle.first : middle.end) = edge;
                    blockEnd = edge;
                } else {
                    runs.push_back({backwards ? edge : start, {lastDepth}, 0, lastSeparator ? -1 : 0});
                }
                start = edge;
            };
            // Walk to the next known span, then jump over all its descendants.
            // A shallower boundary on each side keeps distinct known spans apart.
            for (;;) {
                const auto stop = backwards ? (block == blocks_.begin() ? 0 : std::prev(block)->second.end)
                                            : (block == blocks_.end() ? count : block->first);
                auto gap = std::ranges::lower_bound(separators, edge);
                const auto nextGap = [&] {
                    if (backwards) { return gap == separators.begin() ? count : *--gap; }
                    return gap == separators.end() ? count : *gap++;
                };
                auto at = nextGap();
                while (edge != stop) {
                    const auto row = backwards ? edge - 1 : edge;
                    const auto d = read(row);
                    if (!*living || generation != list.generation_) { return false; }
                    if (d < level) { break; }
                    const bool separator = row == at;
                    if (separator) { at = nextGap(); }
                    if (d != lastDepth || separator != lastSeparator) {
                        record();
                        if (runs.size() == blockSize) { finish(); runs.reserve(blockSize); }
                        lastDepth = d;
                        lastSeparator = separator;
                    }
                    edge = backwards ? row : row + 1;
                }
                record();
                finish();
                if (edge != stop || !edge || edge == count || version != blocks_.size()) { break; }
                edge = backwards ? std::prev(block)->second.covered.first : block->second.covered.end;
                block = blocks_.lower_bound(edge);
                start = blockEnd = edge;
            }
            (backwards ? span.first : span.end) = edge;
            return true;
        };
        if (!scan(std::true_type{}) || (version == blocks_.size() && !scan(std::false_type{}))) { return false; }
        // A nested position query may have filled part of the same span.
        if (version != blocks_.size()) { return true; }
        auto& entry = pending ? (*pending)[middle.first] : blocks_.try_emplace(next, middle.first)->second;
        entry.end = middle.end;
        entry.covered = span;
        entry.single.first = middle.first;
        if (pending) {
            entry.single.depth = depth;
            add(*pending, span);
        } else {
            entry.single.parent = span.first;
            entry.single.size = static_cast<int>(std::min<std::size_t>(middle.end - middle.first, INT_MAX));
        }
        if (span.first != middle.first) { blocks_.find(span.first)->second.covered = span; }
        if (span.end != middle.end) { std::prev(blocks_.lower_bound(span.end))->second.covered = span; }
        return true;
    }
private:
    // Bound growth and copying when a tree changes depth at every row.
    static constexpr std::size_t blockSize = 4096;
    struct Block {
        std::size_t end;
        RowRange covered;
        Run single{};   // A block with one run needs no vector allocation.
        std::vector<Run> runs;
    };
    using Blocks = std::map<std::size_t, Block>;
    Blocks blocks_;

    void add(Blocks& pending, RowRange span) {
        struct Group { std::size_t depth, end{}, count{}; Run* last{}; };
        std::vector<Group> groups;
        const auto close = [&] {
            const auto group = groups.back();
            groups.pop_back();
            const auto parent = groups.empty() ? span.first : groups.back().end;
            for (auto* run = group.last; run;) {
                const auto previous = run->previous;
                run->parent = parent;
                run->size = static_cast<int>(std::min<std::size_t>(group.count, INT_MAX));
                run = previous;
            }
        };
        // The vectors no longer grow. Link each group through its runs until
        // its size is known, then replace the links with the parent position.
        for (auto& [first, block] : pending) {
            block.covered = span;
            const auto runs = block.runs.empty() ? std::span{&block.single, 1u} : std::span{block.runs};
            for (std::size_t i = 0; i < runs.size(); ++i) {
                auto& run = runs[i];
                while (!groups.empty() && groups.back().depth > run.depth) { close(); }
                if (groups.empty() || groups.back().depth < run.depth) { groups.push_back({run.depth}); }
                auto& group = groups.back();
                group.end = i + 1 < runs.size() ? runs[i + 1].first : block.end;
                if (run.size < 0) { continue; }
                run.before = static_cast<int>(std::min<std::size_t>(group.count, INT_MAX));
                run.previous = group.last;
                group.last = &run;
                group.count += group.end - run.first;
            }
        }
        while (!groups.empty()) { close(); }
        blocks_.merge(pending);
    }
};
}
