#pragma once

#include "Timing.hpp"
#include <composia/Button.hpp>
#include <composia/Lifetime.hpp>
#include <composia/Timer.hpp>
#include <shobjidl_core.h>
#include <array>
#include <thread>

namespace clockwork {

class Clock final : public composia::Window {
public:
    // Times and settings are kept in the file. Without one, every run starts afresh.
    explicit Clock(composia::Application&, std::filesystem::path file = {});
    ~Clock() override;

    enum class Mode { clock, timer, stopwatch, alarm };
    [[nodiscard]] Mode mode() const noexcept { return static_cast<Mode>(state_.mode); }
    [[nodiscard]] const State& state() const noexcept { return state_; }
    [[nodiscard]] bool ringing() const noexcept { return ringing_; }
    // What the window shows and UI Automation reads.
    [[nodiscard]] std::wstring text() const { return accessible_.value(); }
    void show_mode(Mode);
    void ring(std::wstring_view reason);
    void silence();

private:
    struct Label {
        std::wstring value;
        float size{};
        std::optional<composia::TextLayout> text;
    };
    void arrange();
    void place_window();
    void set_compact(bool);
    void primary();
    void secondary();
    void adjust(std::size_t button);
    void lap();
    void tick();
    void turn_hands(const SYSTEMTIME&);
    void dial(Steady now);
    void progress(Steady now);
    void store() noexcept;
    [[nodiscard]] bool compact() const noexcept { return state_.compact; }
    bool on_shortcut(const composia::KeyEvent&);
    void on_resize() override;
    void on_paint() override;
    void on_appearance_changed() override;
    std::optional<LRESULT> on_message(UINT, WPARAM, LPARAM) override;

    std::filesystem::path file_;
    State state_;
    std::size_t firstLap_{};                       // The top row of the lap list.
    bool ringing_{};
    int beeps_{};
    std::chrono::system_clock::time_point alarmAt_{};
    std::wstring title_, digits_, detail_;
    std::array<Label, 24> labels_;

    composia::CompositionWindowTarget target_;
    composia::composition::ShapeVisual face_, hands_;
    composia::composition::CompositionEllipseGeometry ring_;
    composia::composition::CompositionColorBrush accent_, ink_;
    std::array<composia::composition::CompositionSpriteShape, 3> hand_;
    std::array<float, 3> angle_{};
    composia::Accessible accessible_;
    std::array<std::unique_ptr<composia::Button>, 4> tabs_, steps_;
    composia::Button primary_, secondary_, pin_, close_;
    std::vector<composia::Connection> connections_;
    composia::Timer refresh_, bell_;
    wil::com_ptr<ITaskbarList3> taskbar_;
    std::jthread writer_;
    composia::Lifetime lifetime_;
};
}
