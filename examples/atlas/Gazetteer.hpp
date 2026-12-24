#pragma once

#include "Names.hpp"
#include <functional>
#include <mutex>
#include <thread>

namespace atlas {

// Every town in the world, which Atlas brings along. Opening takes a moment, so it happens on a
// worker when someone is about to search.
class Gazetteer {
public:
    // Calls back on the worker, once. Later calls do nothing.
    void open(std::function<void()> ready);
    // Nothing until it is open.
    [[nodiscard]] std::vector<Found> search(std::wstring_view query, Point from, std::size_t most = 40) const;

private:
    [[nodiscard]] std::shared_ptr<const Names> towns() const;

    mutable std::mutex mutex_;
    std::shared_ptr<const Names> towns_;
    std::jthread worker_;
};
}
