#pragma once
#include <composia/Controls.hpp>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace composia::controls {

// Each leaf covers a small block of rows. The tree stores both the sum for positioning
// and the minimum for checking drawing precision. A batch touches only its blocks and
// their ancestors, even when the shortest row grows.
class List::Heights {
    static constexpr std::size_t block = 32;
    struct Node {
        double sum{};
        float shortest{std::numeric_limits<float>::max()};
    };
    std::vector<float> rows_;
    std::size_t leaves_;
    std::vector<Node> tree_;   // Root at 1, children at 2i and 2i+1.

    void rebuild(RowRange range) noexcept {
        auto first = leaves_ + range.first / block;
        auto last = leaves_ + (range.end - 1) / block;
        for (auto i = first; i <= last; ++i) {
            Node node;
            const auto start = (i - leaves_) * block;
            const auto end = std::min(start + block, rows_.size());
            for (auto row = start; row < end; ++row) {
                node.sum += rows_[row];
                node.shortest = std::min(node.shortest, rows_[row]);
            }
            tree_[i] = node;
        }
        while (first > 1) {
            first /= 2;
            last /= 2;
            for (auto i = first; i <= last; ++i) {
                const auto& left = tree_[2 * i];
                const auto& right = tree_[2 * i + 1];
                tree_[i] = {left.sum + right.sum, std::min(left.shortest, right.shortest)};
            }
        }
    }
public:
    explicit Heights(std::vector<float> rows)
        : rows_(std::move(rows)), leaves_(std::bit_ceil((rows_.size() + block - 1) / block)), tree_(2 * leaves_) {
        rebuild({0, rows_.size()});
        validate_extent(tree_[1].sum, tree_[1].shortest);
    }

    static float checked(float height) {
        if (!std::isfinite(height) || height <= 0) { throw std::invalid_argument("Expected a positive row height"); }
        return height;
    }
    static void validate_extent(double extent, float shortest) {
        // Reject an extent at which adjacent rows can coincide in single-precision DIPs.
        if (extent > std::numeric_limits<float>::max() ||
            static_cast<float>(extent) - std::nextafter(static_cast<float>(extent), 0.f) > shortest) {
            throw std::length_error("List exceeds the drawing coordinate range");
        }
    }

    void replace(RowRange range, std::span<float> heights) {
        const auto exchange = [&] {
            std::swap_ranges(heights.begin(), heights.end(), rows_.data() + range.first);
            rebuild(range);
        };
        exchange();
        try { validate_extent(tree_[1].sum, tree_[1].shortest); }
        catch (...) { exchange(); throw; }
    }

    float height(std::size_t i) const noexcept { return rows_[i]; }
    double top(std::size_t i) const noexcept {
        if (i == rows_.size()) { return tree_[1].sum; }
        double sum{};
        for (auto node = leaves_ + i / block; node > 1; node /= 2) {
            if (node % 2) { sum += tree_[node - 1].sum; }
        }
        for (auto row = i - i % block; row < i; ++row) { sum += rows_[row]; }
        return sum;
    }

    // Number of rows ending at or before y. At the lower viewport edge count any
    // partially visible row too, but exclude a row starting exactly on that edge.
    std::size_t index(double y, bool roundUp = false) const noexcept {
        if (y >= tree_[1].sum) { return rows_.size(); }
        std::size_t node = 1;
        while (node < leaves_) {
            node *= 2;
            if (y >= tree_[node].sum) {
                y -= tree_[node].sum;
                ++node;
            }
        }
        auto row = (node - leaves_) * block;
        while (row < rows_.size() && y >= rows_[row]) { y -= rows_[row++]; }
        return row + (roundUp && y > 0 && row < rows_.size());
    }
};
}
