#pragma once

#include <composia/Button.hpp>
#include <composia/Timer.hpp>
#include <chrono>
#include <vector>

namespace clockwork {

// The elapsed time comes from a monotonic clock. Timer notifications are only for display.
struct Watch {
    using Time = std::chrono::steady_clock::time_point;
    using Duration = std::chrono::steady_clock::duration;
    Duration held{};
    Time start{};
    bool running{};

    Duration elapsed(Time now) const { return running ? held + (now - start) : held; }
    void toggle(Time now) {
        held = elapsed(now);
        start = now;
        running = !running;
    }
};

class Clock final : public composia::Window {
public:
    explicit Clock(composia::Application&);

private:
    enum class Mode { clock, timer, stopwatch };
    void arrange();
    void on_resize() override;
    void change(Mode);
    void compact();
    void adjust(int minutes);
    void toggle();
    void lap();
    void tick();
    void dial();
    void on_paint() override;
    void on_appearance_changed() override;
    std::optional<LRESULT> on_message(UINT, WPARAM, LPARAM) override;

    Mode mode_{};
    bool small_{}, twelveHour_{};
    Watch timer_, watch_;
    std::chrono::minutes duration_{5};
    std::vector<Watch::Duration> laps_;
    std::size_t lap_{};
    std::wstring digits_, detail_, title_;
    struct Label {
        std::wstring value;
        std::optional<composia::TextLayout> text;
    };
    Label name_, caption_, reading_, note_;

    composia::CompositionWindowTarget target_;
    composia::composition::CompositionEllipseGeometry ring_;
    composia::composition::ShapeVisual face_;
    composia::composition::CompositionColorBrush ink_;
    composia::Accessible accessible_;
    composia::Button clock_, countdown_, stopwatch_, primary_, secondary_, less_, more_, pin_, close_;
    std::vector<composia::Connection> actions_;
    composia::Timer refresh_;
};

}
