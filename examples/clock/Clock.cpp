#include "Clock.hpp"
#include <composia/ScopedSurfaceDraw.hpp>
#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

using namespace composia;
using namespace std::chrono;

namespace clockwork {
namespace {
struct Colors { std::uint32_t paper, text, muted, track, accent, onAccent; };

Colors colors(const Appearance& look) {
    const auto& c = look.colors;
    if (look.highContrast) { return {c.window, c.windowText, c.windowText, c.grayText, c.highlight, c.highlightText}; }
    return look.dark ? Colors{0x171D28, 0xF9F6EE, 0xB2BCCD, 0x323C4D, 0xFFB875, 0x251909}
                     : Colors{0xF8F6F0, 0x16263C, 0x526278, 0xE1E4E6, 0xBB4819, 0xFFFFFF};
}

Button::Painter paint_button(bool active) {
    return [active](ScopedSurfaceDraw& d, numerics::float2 size, const Button::State& state) {
        const auto c = colors(state.appearance);
        const bool contrast = state.appearance.highContrast;
        const bool hot = state.enabled && (state.hovered || state.pressed);
        const bool highlighted = active || (contrast && hot);
        const auto ink = !state.enabled ? (contrast ? c.track : c.muted) : highlighted ? c.onAccent : c.text;
        const auto& dc = d.context();
        d.clear_opaque(c.paper);
        const D2D1_ROUNDED_RECT box{{2, 2, size.x - 2, size.y - 2}, 10, 10};
        if (highlighted || hot) {
            dc->FillRoundedRectangle(box, d.solid_brush(highlighted ? c.accent : c.track));
        }
        if (contrast) { dc->DrawRoundedRectangle(box, d.solid_brush(state.enabled ? c.text : c.track)); }
        dc->DrawTextLayout({0, state.pressed ? 1.f : 0.f}, state.label.layout().get(), d.solid_brush(ink));
        if (state.focusVisible) { dc->DrawRoundedRectangle(box, d.solid_brush(ink), 2); }
    };
}

std::wstring reading(Watch::Duration elapsed) {
    const auto t = duration_cast<seconds>(elapsed).count();
    return t < 3600 ? std::format(L"{:02}:{:02}", t / 60, t % 60)
                    : std::format(L"{}:{:02}:{:02}", t / 3600, t / 60 % 60, t % 60);
}
}

Clock::Clock(Application& app)
    : Window(app, L"Composia Clock", 400, 490, Options{.style={}, .content=Content::composition,
          .frame=Frame::borderless, .corners=Corners::round, .shadow=true}),
      target_(*this, CompositionWindowTarget::Hosting::shared),
      ring_(app.compositor().CreateEllipseGeometry()), face_(app.compositor().CreateShapeVisual()),
      ink_(app.compositor().CreateColorBrush()),
      accessible_(*this, {.name=L"Composia Clock", .controlType=UIA_WindowControlTypeId, .value=true}),
      clock_(*this, L"Clock"), countdown_(*this, L"Timer"), stopwatch_(*this, L"Stopwatch"),
      primary_(*this, L"12-hour", paint_button(true)), secondary_(*this, L"Reset"),
      less_(*this, L"−1 min"), more_(*this, L"+1 min"), pin_(*this, L"Float"), close_(*this, L"Close"),
      refresh_(app, [this] { tick(); }) {
    set_frame_hit_test([](layout::Point) { return HTCAPTION; });
    actions_.push_back(on_destroy([this] { refresh_.stop(); }));
    for (auto* button : {&secondary_, &less_, &more_, &pin_, &close_}) { button->set_painter(paint_button(false)); }

    ring_.Center({150, 150});
    ring_.Radius({140, 140});
    auto arc = app.compositor().CreateSpriteShape(ring_);
    arc.StrokeBrush(ink_);
    arc.StrokeThickness(6);
    face_.Shapes().Append(arc);
    face_.Size({300, 300});
    face_.CenterPoint({150, 150, 0});
    face_.RotationAngleInDegrees(-90);
    face_.Offset({50, 110, 0});
    target_.root().Children().InsertAtTop(face_);

    actions_.push_back(clock_.on_click([this] { change(Mode::clock); }));
    actions_.push_back(countdown_.on_click([this] { change(Mode::timer); }));
    actions_.push_back(stopwatch_.on_click([this] { change(Mode::stopwatch); }));
    actions_.push_back(primary_.on_click([this] { toggle(); }));
    actions_.push_back(secondary_.on_click([this] {
        if (mode_ == Mode::stopwatch && watch_.running) { lap(); return; }
        if (mode_ == Mode::timer) { timer_ = {}; }
        else { watch_ = {}; laps_.clear(); lap_ = 0; }
        arrange();
    }));
    actions_.push_back(less_.on_click([this] { adjust(-1); }));
    actions_.push_back(more_.on_click([this] { adjust(1); }));
    actions_.push_back(pin_.on_click([this] { compact(); }));
    actions_.push_back(close_.on_click([this] { PostMessageW(hwnd(), WM_CLOSE, 0, 0); }));
    change(Mode::clock);
    on_appearance_changed();
}

void Clock::change(Mode mode) {
    mode_ = mode;
    clock_.set_painter(paint_button(mode == Mode::clock));
    countdown_.set_painter(paint_button(mode == Mode::timer));
    stopwatch_.set_painter(paint_button(mode == Mode::stopwatch));
    arrange();
}

void Clock::arrange() {
    const bool clock = mode_ == Mode::clock, timer = mode_ == Mode::timer;
    const auto& watch = timer ? timer_ : watch_;
    primary_.set_label(clock ? (twelveHour_ ? L"24-hour" : L"12-hour") : timer && timer_.held >= duration_ ? L"Restart" :
        watch.running ? L"Pause" : watch.held.count() ? L"Resume" : L"Start");
    secondary_.set_label(!timer && watch.running ? L"Lap" : L"Reset");
    less_.set_label(timer ? L"−1 min" : L"Previous");
    more_.set_label(timer ? L"+1 min" : L"Next");
    const bool less = timer ? duration_ > 1min : lap_ > 0;
    const bool more = timer ? duration_ < 99min : lap_ + 1 < laps_.size();
    if ((!less && less_.focused()) || (!more && more_.focused())) { primary_.focus(); }
    less_.set_enabled(less);
    more_.set_enabled(more);
    on_resize();
    tick();
    dial();
}

void Clock::on_resize() {
    const bool clock = mode_ == Mode::clock;
    const bool adjust = mode_ == Mode::timer ? !timer_.running : !clock && !laps_.empty();
    const auto place = [](Button& b, float x, float y, float w, bool visible = true) {
        if (visible) { b.set_bounds({x, y, w, 38}); }
        b.show(visible ? SW_SHOWNOACTIVATE : SW_HIDE);
    };
    place(pin_, 244, 8, 80);
    place(close_, 324, 8, 66);
    place(clock_, 26, 55, 116, !small_);
    place(countdown_, 142, 55, 116, !small_);
    place(stopwatch_, 258, 55, 116, !small_);
    place(less_, 112, 307, 88, !small_ && adjust);
    place(more_, 200, 307, 88, !small_ && adjust);
    place(primary_, small_ ? 270.f : clock ? 128.f : 52.f, small_ ? 64.f : 426.f, small_ ? 112.f : 144.f);
    place(secondary_, 204, 426, 144, !small_ && !clock);
    face_.IsVisible(!small_);
    invalidate();
}

void Clock::compact() {
    small_ = !small_;
    reading_ = caption_ = {};
    pin_.set_label(small_ ? L"Expand" : L"Float");
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(hwnd(), small_ ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0,
        MulDiv(400, dpi(), 96), MulDiv(small_ ? 128 : 490, dpi(), 96), SWP_NOMOVE | SWP_NOACTIVATE));
    tick();
    dial();
}

void Clock::adjust(int minutes) {
    if (mode_ == Mode::timer && !timer_.running) {
        duration_ = std::clamp(duration_ + std::chrono::minutes{minutes}, 1min, 99min);
        timer_ = {};
    } else if (mode_ == Mode::stopwatch && !laps_.empty()) {
        if (minutes < 0 && lap_) { --lap_; }
        if (minutes > 0 && lap_ + 1 < laps_.size()) { ++lap_; }
    }
    arrange();
}

void Clock::toggle() {
    if (mode_ == Mode::clock) { twelveHour_ = !twelveHour_; }
    else {
        auto& watch = mode_ == Mode::timer ? timer_ : watch_;
        if (mode_ == Mode::timer && watch.held >= duration_) { watch = {}; }
        watch.toggle(steady_clock::now());
        if (mode_ == Mode::timer && watch.held > duration_) { watch.held = duration_; }
    }
    arrange();
}

void Clock::lap() {
    laps_.push_back(watch_.elapsed(steady_clock::now()));
    lap_ = laps_.size() - 1;
    arrange();
    accessible_.announce(detail_, L"lap");
}

// The countdown runs between notifications, even if the UI thread is busy.
void Clock::dial() {
    ring_.StopAnimation(L"TrimEnd");
    if (small_ || mode_ != Mode::timer) {
        ring_.TrimEnd(1);
        return;
    }
    const auto left = std::max(Watch::Duration::zero(), duration_ - timer_.elapsed(steady_clock::now()));
    const auto fraction = static_cast<float>(duration<double>(left) / duration_);
    ring_.TrimEnd(fraction);
    if (timer_.running && left >= 1ms && application().appearance().animations) {
        const auto& compositor = application().compositor();
        auto animation = compositor.CreateScalarKeyFrameAnimation();
        animation.InsertKeyFrame(0, fraction);
        animation.InsertKeyFrame(1, 0, compositor.CreateLinearEasingFunction());
        animation.Duration(duration_cast<milliseconds>(left));
        ring_.StartAnimation(L"TrimEnd", animation);
    }
}

void Clock::tick() {
    refresh_.stop();
    if (!hwnd()) { return; }
    const auto now = steady_clock::now();
    const auto left = duration_ - timer_.elapsed(now);
    if (timer_.running && left <= 0s) {
        timer_ = {duration_};
        MessageBeep(MB_ICONINFORMATION);
        accessible_.announce(L"Timer finished", L"timer");
        change(Mode::timer);
        return;
    }
    milliseconds delay = timer_.running ? ceil<milliseconds>(left) : 0ms;
    if (mode_ == Mode::clock) {
        SYSTEMTIME time{};
        GetLocalTime(&time);
        const auto h = time.wHour;
        digits_ = std::format(L"{:02}:{:02}:{:02}", twelveHour_ ? (h + 11) % 12 + 1 : h, time.wMinute, time.wSecond);
        title_ = twelveHour_ ? (h < 12 ? L"AM" : L"PM") : L"LOCAL TIME";
        wchar_t date[128]{};
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &time, L"ddd, d MMMM", date, ARRAYSIZE(date), nullptr);
        detail_ = date;
        delay = milliseconds{1000 - time.wMilliseconds};
    } else if (mode_ == Mode::timer) {
        title_ = left <= 0s ? L"FINISHED" : timer_.running ? L"REMAINING" : L"COUNTDOWN";
        digits_ = reading(ceil<seconds>(left));
        detail_ = duration_ == 1min ? L"1 minute" : std::format(L"{} minutes", duration_.count());
        if (timer_.running) { delay = ceil<milliseconds>(left - (ceil<seconds>(left) - 1s)); }
        if (!application().appearance().animations) { dial(); }
    } else {
        const auto elapsed = duration_cast<milliseconds>(watch_.elapsed(now)).count();
        title_ = watch_.running ? L"ELAPSED" : L"STOPWATCH";
        digits_ = reading(watch_.elapsed(now)) + std::format(L".{}", elapsed / 100 % 10);
        detail_ = L"";
        if (!laps_.empty()) {
            const auto split = laps_[lap_] - (lap_ ? laps_[lap_ - 1] : 0s);
            detail_ = std::format(L"Lap {}   {}.{:02}", lap_ + 1, reading(split), duration_cast<milliseconds>(split).count() / 10 % 100);
        }
        if (watch_.running) {
            const milliseconds next{100 - elapsed % 100};
            delay = delay.count() ? std::min(delay, next) : next;
        }
    }
    if (timer_.running) { delay = std::min(delay, ceil<milliseconds>(left)); }
    if (delay > 0ms) { refresh_.start(delay); }
    accessible_.set_value(title_ + L" " + digits_ + L" " + detail_);
    invalidate(small_ ? layout::Rect{8, 44, 246, 78} : layout::Rect{75, 180, 250, 125});
}

void Clock::on_appearance_changed() {
    const auto color = colors(application().appearance()).accent;
    ink_.Color({255, GetBValue(color), GetGValue(color), GetRValue(color)});
    dial();
}

void Clock::on_paint() {
    target_.render(*this, [&](ScopedSurfaceDraw& d, numerics::float2 size) {
        const auto c = colors(application().appearance());
        const auto& dc = d.context();
        d.clear_opaque(c.paper);
        if (application().appearance().highContrast) {
            dc->DrawRectangle({0.5f, 0.5f, size.x - 0.5f, size.y - 0.5f}, d.solid_brush(c.text));
        }
        const auto label = [&](Label& l, std::wstring_view value, float x, float y, float w, float size, unsigned color) {
            if (value.empty()) { return; }
            if (!l.text || l.value != value) {
                l.text.emplace(d.text_factory().get(), value, size, DWRITE_FONT_WEIGHT_SEMI_BOLD);
                l.text->resize(w, size * 1.5f);
                THROW_IF_FAILED(l.text->layout()->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER));
                THROW_IF_FAILED(l.text->layout()->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
                l.value = value;
            }
            dc->DrawTextLayout({x, y}, l.text->layout().get(), d.solid_brush(color));
        };
        dc->FillEllipse({{28, 27}, 6, 6}, d.solid_brush(c.accent));
        label(name_, L"Composia Clock", 39, 16, 122, 15, c.text);
        if (small_) {
            label(reading_, digits_, 8, 48, 244, 36, c.text);
            label(caption_, title_, 8, 96, 244, 11, c.muted);
            return;
        }
        dc->DrawEllipse({{200, 260}, 140, 140}, d.solid_brush(c.track), 6);
        for (int i = 0; i < 60; ++i) {
            const float angle = i * std::numbers::pi_v<float> / 30;
            const auto point = [angle](float r) { return D2D1_POINT_2F{200 + r * std::sin(angle), 260 - r * std::cos(angle)}; };
            dc->DrawLine(point(i % 5 ? 123.f : 116.f), point(127), d.solid_brush(i % 5 ? c.track : c.muted), 2);
        }
        label(caption_, title_, 95, 196, 210, 12, c.accent);
        label(reading_, digits_, 75, 212, 250, digits_.size() > 8 ? 36.f : 48.f, c.text);
        label(note_, detail_, 92, 277, 216, 15, c.muted);
    });
}

std::optional<LRESULT> Clock::on_message(UINT message, WPARAM, LPARAM) {
    if (message == WM_TIMECHANGE || message == WM_POWERBROADCAST) { tick(); dial(); }
    return std::nullopt;
}
}
