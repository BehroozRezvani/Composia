#pragma once

#include <algorithm>
#include <functional>
#include <exception>
#include <memory>
#include <utility>
#include <vector>

namespace composia {

// Keeps one Signal callback connected; destroying or reassigning it disconnects. Movable, not
// copyable. A default-constructed Connection is connected to nothing.
class Connection {
public:
    Connection() = default;
    explicit Connection(std::shared_ptr<bool> active)
        : disconnect_([active = std::move(active)] noexcept { if (active) { *active = false; } }) {}
    ~Connection() { disconnect(); }
    Connection(Connection&& other) noexcept { disconnect_.swap(other.disconnect_); }
    Connection& operator=(Connection&& other) noexcept {
        Connection previous(std::move(other));
        disconnect_.swap(previous.disconnect_);
        return *this;
    }
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
    void disconnect() noexcept {
        if (auto release = std::exchange(disconnect_, nullptr)) { release(); }
    }

private:
    template<class...> friend class Signal;
    friend class Window;
    std::move_only_function<void() noexcept> disconnect_;
};

// A list of callbacks to notify. Connections and notifications belong to the owning UI thread.
template<class... Args>
class Signal {
public:
    // Adds a callback that runs on every later emit for as long as the Connection lives.
    Connection connect(std::function<void(Args...)> callback) {
        std::erase_if(slots_, [](const auto& slot) { return !slot->active; });
        auto slot = std::make_shared<Slot>(std::move(callback));
        Connection connection;
        connection.disconnect_ = [weak = std::weak_ptr{slot}] noexcept {
            if (const auto current = weak.lock()) {
                current->active = false;
                if (!current->calls) { current->callback = nullptr; }
            }
        };
        slots_.push_back(std::move(slot));
        return connection;
    }

    // True while any callback is connected.
    [[nodiscard]] bool connected() const noexcept {
        return std::ranges::any_of(slots_, [](const auto& slot) { return slot->active; });
    }
    // Calls the callbacks connected when it starts, skipping any disconnected meanwhile; callbacks
    // connected during the call first run on the next one. Every callback runs even if one
    // throws, and the first exception is rethrown afterwards.
    void emit(Args... args) {
        if (slots_.empty()) { return; }
        if (slots_.size() == 1) {
            if (!slots_.front()->active) { slots_.clear(); return; }
        } else {
            std::erase_if(slots_, [](const auto& slot) { return !slot->active; });
            if (slots_.empty()) { return; }
        }
        std::exception_ptr firstError;
        const auto invoke = [&](const auto& slot) {
            if (!slot->active) { return; }
            ++slot->calls;
            try { slot->callback(args...); }
            catch (...) { if (!firstError) { firstError = std::current_exception(); } }
            // A nested emission can disconnect the same callable while it is still executing.
            if (--slot->calls == 0 && !slot->active) { slot->callback = nullptr; }
        };
        if (slots_.size() == 1) {
            const auto only = slots_.front();   // Keep it alive without allocating a vector.
            invoke(only);
        } else {
            const auto snapshot = slots_;
            for (const auto& slot : snapshot) { invoke(slot); }
        }
        if (firstError) { std::rethrow_exception(firstError); }
    }

private:
    struct Slot {
        std::function<void(Args...)> callback;
        unsigned calls{};
        bool active{true};
    };
    std::vector<std::shared_ptr<Slot>> slots_;
};

}
