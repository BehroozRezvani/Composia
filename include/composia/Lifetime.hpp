#pragma once

#include <functional>
#include <memory>
#include <utility>

namespace composia {

// Keep a Lifetime member for callbacks that can outlive their owner, for example
// app.post(lifetime_.guard([this] { refresh(); })). Run callbacks, end and destroy
// the lifetime on the same UI thread. Call end() before teardown that can reenter.
class Lifetime {
public:
    Lifetime() = default;
    Lifetime(const Lifetime&) = delete;
    Lifetime& operator=(const Lifetime&) = delete;

    // Keep this predicate across calls that might destroy the owner.
    [[nodiscard]] auto watch() const noexcept {
        return [weak = std::weak_ptr{token_}] noexcept { return !weak.expired(); };
    }

    // A void callback. Checks only on entry and never extends the owner's lifetime.
    template<class Callback>
    [[nodiscard]] auto guard(Callback callback) const {
        return [alive = watch(), callback = std::move(callback)](auto&&... args) mutable {
            if (alive()) { std::invoke(callback, std::forward<decltype(args)>(args)...); }
        };
    }

    void end() noexcept { token_.reset(); }

private:
    std::shared_ptr<char> token_ = std::make_shared<char>();
};

}
