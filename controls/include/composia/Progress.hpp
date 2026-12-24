#pragma once

#include <composia/Control.hpp>

namespace composia::controls {

// A noninteractive indicator. A missing value means busy with no known fraction.
// The renderer chooses the shape and any animation. Values must be finite and in range.
class Progress final : public Control {
public:
    explicit Progress(std::wstring name, double minimum = 0, double maximum = 100,
                      std::optional<double> value = std::nullopt);
    [[nodiscard]] double minimum() const noexcept { return minimum_; }
    [[nodiscard]] double maximum() const noexcept { return maximum_; }
    [[nodiscard]] std::optional<double> value() const noexcept;
    void set_value(std::optional<double>);
private:
    double minimum_, maximum_;
};

}
