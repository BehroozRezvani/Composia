#include <composia/Progress.hpp>
#include <composia/ElementAccessibility.hpp>
#include <cmath>
#include <stdexcept>

namespace composia::controls {

Progress::Progress(std::wstring name, double minimum, double maximum, std::optional<double> value)
    : Control(std::move(name), UIA_ProgressBarControlTypeId), minimum_(minimum), maximum_(maximum) {
    if (!(minimum < maximum) || !std::isfinite(maximum - minimum)) {
        throw std::invalid_argument("Progress needs a positive finite range");
    }
    set_focusable(false);
    set_preferred_size({96, 4});
    set_value(value);
}

std::optional<double> Progress::value() const noexcept {
    if (auto* a = accessibility()) {
        if (auto* range = std::get_if<ElementAccessibility::RangeValue>(&a->value)) { return range->value; }
    }
    return std::nullopt;
}

void Progress::set_value(std::optional<double> next) {
    const auto previous = value();
    if (previous == next) { return; }
    if (previous && next) {
        set_accessible_value(*next);
        return;
    }
    // No setter makes RangeValue read-only. A busy indicator omits the pattern.
    auto info = accessibility() ? *accessibility() : ElementAccessibility{.controlType = UIA_ProgressBarControlTypeId};
    if (next) { info.value = ElementAccessibility::RangeValue{*next, minimum_, maximum_, 0, 0}; }
    else { info.value = std::monostate{}; }
    set_accessibility(std::move(info));
}

}
