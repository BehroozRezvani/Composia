#include "Clock.hpp"
#include <composia/Application.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

using namespace composia;
using namespace std::chrono;

namespace clockwork {
namespace {
constexpr int width = 400, height = 540, compactHeight = 128;
constexpr layout::Point center{200, 240};
constexpr float radius = 125, faceSize = 300;
constexpr int lapRows = 3;
constexpr std::array tabNames{L"Clock", L"Timer", L"Stopwatch", L"Alarm"};

struct Colors { std::uint32_t paper, text, muted, track, accent, onAccent; };

Colors colors(const Appearance& look) {
    const auto& c = look.colors;
    if (look.highContrast) { return {c.window, c.windowText, c.windowText, c.grayText, c.highlight, c.highlightText}; }
    return look.dark ? Colors{0x171D28, 0xF9F6EE, 0xB2BCCD, 0x323C4D, 0xFFB875, 0x251909}
                     : Colors{0xF8F6F0, 0x16263C, 0x526278, 0xD9DDE2, 0xBB4819, 0xFFFFFF};
}

winrt::Windows::UI::Color opaque(std::uint32_t rgb) {
    return {255, static_cast<std::uint8_t>(rgb >> 16), static_cast<std::uint8_t>(rgb >> 8), static_cast<std::uint8_t>(rgb)};
}

Button::Painter paint_button(bool active) {
    return [active](ScopedSurfaceDraw& d, numerics::float2 size, const Button::State& state) {
        const auto c = colors(state.appearance);
        const bool contrast = state.appearance.highContrast;
        const bool hot = state.enabled && (state.hovered || state.pressed);
        const bool lit = state.enabled && (active || (contrast && hot));
        const auto ink = !state.enabled ? (contrast ? c.track : c.muted) : lit ? c.onAccent : c.text;
        const auto& dc = d.context();
        d.clear_opaque(c.paper);
        const D2D1_ROUNDED_RECT box{{2, 2, size.x - 2, size.y - 2}, 10, 10};
        if (lit || hot) { dc->FillRoundedRectangle(box, d.solid_brush(lit ? c.accent : c.track, state.pressed ? .8f : 1)); }
        if (contrast) { dc->DrawRoundedRectangle(box, d.solid_brush(state.enabled ? c.text : c.track)); }
        dc->DrawTextLayout({0, 0}, state.label.layout().get(), d.solid_brush(ink, state.enabled ? 1 : .6f));
        if (state.focusVisible) { dc->DrawRoundedRectangle(box, d.solid_brush(ink), 2); }
    };
}

milliseconds since_midnight(const SYSTEMTIME& t) {
    return hours{t.wHour} + minutes{t.wMinute} + seconds{t.wSecond} + milliseconds{t.wMilliseconds};
}

std::wstring clock_time(int hour, int minute, bool twelveHour) {
    return std::format(L"{:02}:{:02}", twelveHour ? (hour + 11) % 12 + 1 : hour, minute);
}
}

Clock::Clock(Application& app, std::filesystem::path file)
    : Window(app, L"Composia Clock", width, height, Options{.style = {}, .content = Content::composition,
          .frame = Frame::borderless, .corners = Corners::round, .shadow = true}),
      file_(std::move(file)), state_(file_.empty() ? State{} : load(file_, steady_clock::now(), system_clock::now())),
      target_(*this, CompositionWindowTarget::Hosting::shared), face_(app.compositor().CreateShapeVisual()),
      hands_(app.compositor().CreateShapeVisual()), ring_(app.compositor().CreateEllipseGeometry()),
      accent_(app.compositor().CreateColorBrush()), ink_(app.compositor().CreateColorBrush()),
      hand_{nullptr, nullptr, nullptr},
      accessible_(*this, {.name = L"Composia Clock", .controlType = UIA_WindowControlTypeId, .value = true}),
      primary_(*this, L"Start", paint_button(true)), secondary_(*this, L"Reset", paint_button(false)),
      pin_(*this, L"Mini view", paint_button(false)), close_(*this, L"Close", paint_button(false)),
      refresh_(app, [this] { tick(); }), bell_(app, [this] {
          MessageBeep(MB_ICONEXCLAMATION);
          if (++beeps_ >= 30) { bell_.stop(); }
      }) {
    set_frame_hit_test([](layout::Point) { return HTCAPTION; });

    // Composition draws the arc, which starts at the top, and the hands.
    const auto& compositor = app.compositor();
    ring_.Center({faceSize / 2, faceSize / 2});
    ring_.Radius({radius, radius});
    const auto arc = compositor.CreateSpriteShape(ring_);
    arc.StrokeBrush(accent_);
    arc.StrokeThickness(6);
    face_.Shapes().Append(arc);
    constexpr std::array<std::array<float, 3>, 3> hands{{{62, 7, 0}, {92, 5, 0}, {100, 2, 18}}};   // Length, thickness and tail.
    for (std::size_t i = 0; i < hands.size(); ++i) {
        const auto line = compositor.CreateLineGeometry();
        line.Start({faceSize / 2, faceSize / 2 + hands[i][2]});
        line.End({faceSize / 2, faceSize / 2 - hands[i][0]});
        hand_[i] = compositor.CreateSpriteShape(line);
        hand_[i].StrokeBrush(i == 2 ? accent_ : ink_);
        hand_[i].StrokeThickness(hands[i][1]);
        hand_[i].StrokeStartCap(composition::CompositionStrokeCap::Round);
        hand_[i].StrokeEndCap(composition::CompositionStrokeCap::Round);
        hand_[i].CenterPoint({faceSize / 2, faceSize / 2});
        hands_.Shapes().Append(hand_[i]);
    }
    for (const auto& visual : {face_, hands_}) {
        visual.Size({faceSize, faceSize});
        visual.Offset({center.x - faceSize / 2, center.y - faceSize / 2, 0});
        target_.root().Children().InsertAtTop(visual);
    }

    for (std::size_t i = 0; i < tabs_.size(); ++i) {
        tabs_[i] = std::make_unique<Button>(*this, tabNames[i]);
        steps_[i] = std::make_unique<Button>(*this, L"", paint_button(false));
        connections_.push_back(tabs_[i]->on_click([this, i] { show_mode(static_cast<Mode>(i)); }));
        connections_.push_back(steps_[i]->on_click([this, i] { adjust(i); }));
    }
    connections_.push_back(primary_.on_click([this] { primary(); }));
    connections_.push_back(secondary_.on_click([this] { secondary(); }));
    connections_.push_back(pin_.on_click([this] { set_compact(!compact()); }));
    connections_.push_back(close_.on_click([this] { PostMessageW(hwnd(), WM_CLOSE, 0, 0); }));
    connections_.push_back(on_key_preview([this](const KeyEvent& e) { return on_shortcut(e); }));
    connections_.push_back(on_destroy([this] {
        refresh_.stop();
        bell_.stop();
        store();
    }));
    alarmAt_ = system_clock::now() + state_.alarm.until([] { SYSTEMTIME t{}; GetLocalTime(&t); return since_midnight(t); }());
    place_window();
    on_appearance_changed();
}

Clock::~Clock() = default;

// ---- Actions

void Clock::show_mode(Mode mode) {
    state_.mode = static_cast<int>(mode);
    arrange();
}

void Clock::primary() {
    const auto now = steady_clock::now();
    if (ringing_) { silence(); return; }
    switch (mode()) {
    case Mode::clock: state_.twelveHour = !state_.twelveHour; break;
    case Mode::timer: state_.countdown.toggle(now); break;
    case Mode::stopwatch: state_.stopwatch.watch.toggle(now); break;
    case Mode::alarm: state_.alarm.on = !state_.alarm.on; break;
    }
    arrange();
}

void Clock::secondary() {
    if (mode() == Mode::stopwatch && state_.stopwatch.watch.running) { lap(); return; }
    if (mode() == Mode::stopwatch) { state_.stopwatch.reset(); firstLap_ = 0; }
    if (mode() == Mode::timer) { state_.countdown.reset(); }
    arrange();
}

void Clock::adjust(std::size_t button) {
    constexpr std::array byTimer{-10, -1, 1, 10}, byAlarm{-60, -5, 5, 60};
    if (mode() == Mode::timer) { state_.countdown.adjust(byTimer[button]); }
    if (mode() == Mode::alarm) { state_.alarm.adjust(byAlarm[button]); }
    arrange();
}

void Clock::lap() {
    state_.stopwatch.lap(steady_clock::now());
    const auto count = state_.stopwatch.splits.size();
    firstLap_ = 0;
    arrange();
    accessible_.announce(std::format(L"Lap {}, {}", count, precise(state_.stopwatch.lap_time(count - 1))), L"lap");
}

void Clock::ring(std::wstring_view reason) {
    ringing_ = true;
    beeps_ = 0;
    MessageBeep(MB_ICONEXCLAMATION);
    bell_.start(2s, true);
    // Asks for attention without taking the keyboard from another window.
    FLASHWINFO flash{sizeof(FLASHWINFO), hwnd(), FLASHW_ALL | FLASHW_TIMERNOFG, 0, 0};
    FlashWindowEx(&flash);
    accessible_.announce(reason, L"ring", NotificationProcessing_ImportantAll);
}

void Clock::silence() {
    ringing_ = false;
    bell_.stop();
    FLASHWINFO flash{sizeof(FLASHWINFO), hwnd(), FLASHW_STOP, 0, 0};
    FlashWindowEx(&flash);
    arrange();
}

void Clock::store() noexcept {
    if (file_.empty()) { return; }
    try {
        RECT box{};
        if (hwnd() && !IsIconic(hwnd()) && GetWindowRect(hwnd(), &box)) { state_.position = {box.left, box.top}; }
        // A worker writes, after the write before it has finished.
        writer_ = std::jthread{[file = file_, state = state_, now = steady_clock::now(), wall = system_clock::now()] {
            try { save(file, state, now, wall); } catch (...) { LOG_CAUGHT_EXCEPTION(); }
        }};
    } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}

// ---- Layout

void Clock::place_window() {
    if (compact()) { set_compact(true); }
    if (!state_.position) { center_on(GetDesktopWindow()); return; }
    // The monitor it was on may be gone.
    const auto [x, y] = *state_.position;
    if (!MonitorFromPoint({x + MulDiv(width, dpi(), 192), y + 20}, MONITOR_DEFAULTTONULL)) { center_on(GetDesktopWindow()); return; }
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(hwnd(), nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
}

void Clock::set_compact(bool value) {
    state_.compact = value;
    pin_.set_label(value ? L"Full view" : L"Mini view");
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(hwnd(), value ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0,
        MulDiv(width, dpi(), 96), MulDiv(value ? compactHeight : height, dpi(), 96), SWP_NOMOVE | SWP_NOACTIVATE));
    arrange();
}

void Clock::arrange() {
    const auto now = steady_clock::now();
    const auto& timer = state_.countdown;
    const auto& watch = mode() == Mode::timer ? timer.watch : state_.stopwatch.watch;
    for (std::size_t i = 0; i < tabs_.size(); ++i) { tabs_[i]->set_painter(paint_button(static_cast<int>(i) == state_.mode)); }
    primary_.set_label(ringing_ ? L"Dismiss" : mode() == Mode::clock ? (state_.twelveHour ? L"24-hour" : L"12-hour") :
        mode() == Mode::alarm ? (state_.alarm.on ? L"Turn off" : L"Turn on") : mode() == Mode::timer && timer.finished(now) ? L"Restart" :
        watch.running ? L"Pause" : watch.held.count() ? L"Resume" : L"Start");
    secondary_.set_label(mode() == Mode::stopwatch && watch.running ? L"Lap" : L"Reset");
    constexpr std::array timerSteps{L"−10 min", L"−1 min", L"+1 min", L"+10 min"}, alarmSteps{L"−1 h", L"−5 min", L"+5 min", L"+1 h"};
    for (std::size_t i = 0; i < steps_.size(); ++i) {
        steps_[i]->set_label(mode() == Mode::alarm ? alarmSteps[i] : timerSteps[i]);
        const bool possible = mode() == Mode::alarm || (i < 2 ? timer.duration > Countdown::shortest : timer.duration < Countdown::longest);
        // Keep the keyboard in the window when its button can go no further.
        if (!possible && steps_[i]->focused()) { primary_.focus(); }
        steps_[i]->set_enabled(possible);
    }
    on_resize();
    dial(now);
    store();
    tick();
}

void Clock::on_resize() {
    if (!steps_.back()) { return; }
    const bool full = !compact(), timing = mode() == Mode::timer || mode() == Mode::stopwatch;
    const auto place = [this](Button& button, float x, float y, float w, bool visible) {
        if (visible) { button.set_bounds({x, y, w, 38}); }
        else if (button.focused()) { pin_.focus(); }
        button.show(visible ? SW_SHOWNOACTIVATE : SW_HIDE);
    };
    place(pin_, 244, 8, 80, true);
    place(close_, 324, 8, 66, true);
    for (std::size_t i = 0; i < tabs_.size(); ++i) { place(*tabs_[i], 20 + 90 * static_cast<float>(i), 52, 90, full); }
    const bool steps = full && (mode() == Mode::alarm || (mode() == Mode::timer && !state_.countdown.watch.running));
    for (std::size_t i = 0; i < steps_.size(); ++i) { place(*steps_[i], 36 + 82 * static_cast<float>(i), 412, 82, steps); }
    const bool pair = full && timing && !ringing_;
    place(primary_, compact() ? 270.f : pair ? 52.f : 128.f, compact() ? 64.f : 484.f, compact() ? 112.f : 144.f, true);
    place(secondary_, 204, 484, 144, pair);
    face_.IsVisible(full && mode() != Mode::clock);
    hands_.IsVisible(full && mode() == Mode::clock);
    invalidate();
}

// ---- Time

// Finds what to show and sleeps until the next change anyone could see or hear.
void Clock::tick() {
    refresh_.stop();
    if (!hwnd()) { return; }
    const auto now = steady_clock::now();
    const auto wall = system_clock::now();
    SYSTEMTIME time{};
    GetLocalTime(&time);
    auto wake = milliseconds::max();
    const auto wake_in = [&](milliseconds wait) { wake = std::min(wake, std::max(wait, 1ms)); };

    auto& timer = state_.countdown;
    if (timer.watch.running && timer.finished(now)) {
        timer.watch = {timer.duration};
        ring(L"Timer finished");
        show_mode(Mode::timer);
        return;
    }
    if (timer.watch.running) { wake_in(ceil<milliseconds>(timer.left(now))); }
    if (state_.alarm.on) {
        if (wall >= alarmAt_) {
            alarmAt_ = wall + state_.alarm.until(since_midnight(time));
            ring(L"Alarm");
            show_mode(Mode::alarm);
            return;
        }
        alarmAt_ = wall + state_.alarm.until(since_midnight(time));
        wake_in(ceil<milliseconds>(alarmAt_ - wall));
    }

    // Nothing on a minimized window needs a refresh.
    if (!IsIconic(hwnd())) {
        if (mode() == Mode::clock) {
            title_ = !state_.twelveHour ? L"LOCAL TIME" : time.wHour < 12 ? L"AM" : L"PM";
            digits_ = clock_time(time.wHour, time.wMinute, state_.twelveHour) + std::format(L":{:02}", time.wSecond);
            wchar_t date[128]{};
            GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &time, L"dddd, d MMMM", date, ARRAYSIZE(date), nullptr);
            detail_ = date;
            wake_in(milliseconds{1000 - time.wMilliseconds});
            turn_hands(time);
        } else if (mode() == Mode::timer) {
            const auto left = timer.left(now);
            title_ = left == 0s ? L"FINISHED" : timer.watch.running ? L"REMAINING" : timer.watch.held.count() ? L"PAUSED" : L"TIMER";
            digits_ = reading(ceil<seconds>(left));
            const auto whole = timer.duration.count();
            detail_ = whole == 1 ? L"1 minute" : whole < 60 ? std::format(L"{} minutes", whole) : std::format(L"{} h {:02} min", whole / 60, whole % 60);
            if (timer.watch.running) { wake_in(ceil<milliseconds>(left - (ceil<seconds>(left) - 1s))); }
            if (!application().appearance().animations) { dial(now); }
        } else if (mode() == Mode::stopwatch) {
            const auto elapsed = duration_cast<milliseconds>(state_.stopwatch.watch.elapsed(now));
            const auto laps = state_.stopwatch.splits.size();
            title_ = state_.stopwatch.watch.running ? L"ELAPSED" : elapsed.count() ? L"PAUSED" : L"STOPWATCH";
            digits_ = reading(elapsed) + std::format(L".{}", elapsed.count() / 100 % 10);
            detail_ = laps ? std::format(L"Lap {}  {}", laps + 1, reading(elapsed - state_.stopwatch.splits.back())) : L"";
            if (state_.stopwatch.watch.running) { wake_in(milliseconds{100 - elapsed.count() % 100}); }
        } else {
            const auto wait = ceil<minutes>(state_.alarm.until(since_midnight(time)));
            const int minute = state_.alarm.minute;
            title_ = ringing_ ? L"RINGING" : state_.alarm.on ? L"ALARM ON" : L"ALARM OFF";
            digits_ = clock_time(minute / 60, minute % 60, state_.twelveHour);
            detail_ = state_.twelveHour ? (minute < 720 ? L"AM" : L"PM") : L"";
            if (state_.alarm.on) {
                detail_ += std::format(L"{}in {} h {:02} min", detail_.empty() ? L"" : L"   ", wait / 1h, wait.count() % 60);
                wake_in(milliseconds{60'000 - time.wSecond * 1000 - time.wMilliseconds});
            }
        }
        accessible_.set_value(title_ + L" " + digits_ + L" " + detail_);
        // Only the text changes between ticks. The dial and the buttons keep their pixels.
        if (compact()) { invalidate({8, 44, 256, 80}); }
        else if (mode() == Mode::clock) { invalidate({40, 388, 320, 90}); }
        else { invalidate({85, 175, 230, 130}); }
    }
    progress(now);
    if (wake != milliseconds::max()) { refresh_.start(wake); }
}

// Turns each hand from where it stands. The angles only grow within a day, so no hand runs
// backwards past twelve.
void Clock::turn_hands(const SYSTEMTIME& time) {
    const float whole = static_cast<float>(time.wHour * 3600 + time.wMinute * 60 + time.wSecond);
    const std::array to{whole / 120, whole / 10, whole * 6};
    for (std::size_t i = 0; i < hand_.size(); ++i) {
        const float by = to[i] - angle_[i];
        angle_[i] = to[i];
        hand_[i].StopAnimation(L"RotationAngleInDegrees");
        hand_[i].RotationAngleInDegrees(to[i]);
        // A single step swings. A first showing or a changed clock jumps.
        if (by <= 0 || by > 6 || compact() || !application().appearance().animations) { continue; }
        const auto& compositor = application().compositor();
        const auto swing = compositor.CreateScalarKeyFrameAnimation();
        swing.InsertKeyFrame(0, to[i] - by);
        swing.InsertKeyFrame(1, to[i], compositor.CreateCubicBezierEasingFunction({.3f, 1.6f}, {.6f, 1}));
        swing.Duration(220ms);
        hand_[i].StartAnimation(L"RotationAngleInDegrees", swing);
    }
}

// The countdown runs in the compositor between ticks, even if this thread is busy.
void Clock::dial(Steady now) {
    ring_.StopAnimation(L"TrimEnd");
    const auto& timer = state_.countdown;
    const auto left = timer.left(now);
    const auto fraction = static_cast<float>(duration<double>(left) / timer.duration);
    ring_.TrimEnd(mode() == Mode::timer ? fraction : mode() == Mode::alarm && !state_.alarm.on ? 0.f : 1.f);
    if (mode() != Mode::timer || !timer.watch.running || left < 1ms || compact() || !application().appearance().animations) { return; }
    const auto& compositor = application().compositor();
    const auto run = compositor.CreateScalarKeyFrameAnimation();
    run.InsertKeyFrame(0, fraction);
    run.InsertKeyFrame(1, 0, compositor.CreateLinearEasingFunction());
    run.Duration(duration_cast<milliseconds>(left));
    ring_.StartAnimation(L"TrimEnd", run);
}

// The taskbar button shows the timer while another window covers it.
void Clock::progress(Steady now) {
    const auto& timer = state_.countdown;
    const bool active = timer.watch.elapsed(now).count() != 0;
    if (!taskbar_) {
        if (!active || FAILED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(taskbar_.put())))) { return; }
        LOG_IF_FAILED(taskbar_->HrInit());
    }
    taskbar_->SetProgressState(hwnd(), !active ? TBPF_NOPROGRESS : timer.watch.running ? TBPF_NORMAL : timer.finished(now) ? TBPF_ERROR : TBPF_PAUSED);
    if (active) {
        const auto total = static_cast<ULONGLONG>(duration_cast<seconds>(timer.duration).count());
        taskbar_->SetProgressValue(hwnd(), std::max(1ull, total - static_cast<ULONGLONG>(duration_cast<seconds>(timer.left(now)).count())), total);
    }
}

// ---- Drawing

void Clock::on_appearance_changed() {
    const auto c = colors(application().appearance());
    accent_.Color(opaque(c.accent));
    ink_.Color(opaque(c.text));
    arrange();
}

void Clock::on_paint() {
    target_.render(*this, [&](ScopedSurfaceDraw& d, numerics::float2 size) {
        const auto c = colors(application().appearance());
        const auto& dc = d.context();
        d.clear_opaque(c.paper);
        if (application().appearance().highContrast) { dc->DrawRectangle({.5f, .5f, size.x - .5f, size.y - .5f}, d.solid_brush(c.text)); }
        // Each label shapes its text again only when it changes. A tick repaints one or two.
        std::size_t next{};
        const auto label = [&](std::wstring_view value, layout::Rect box, float font, std::uint32_t color,
                               DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_CENTER) {
            auto& l = labels_[next++];
            if (value.empty()) { return; }
            if (!l.text || l.value != value || l.size != font) {
                l.text.emplace(d.text_factory().get(), value, font, DWRITE_FONT_WEIGHT_SEMI_BOLD);
                THROW_IF_FAILED(l.text->layout()->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
                l.value = value;
                l.size = font;
            }
            l.text->resize(box.width, box.height);
            THROW_IF_FAILED(l.text->layout()->SetTextAlignment(align));
            dc->DrawTextLayout({box.x, box.y}, l.text->layout().get(), d.solid_brush(color));
        };
        dc->FillEllipse({{28, 27}, 6, 6}, d.solid_brush(c.accent));
        label(L"Composia Clock", {42, 16, 160, 24}, 15, c.text, DWRITE_TEXT_ALIGNMENT_LEADING);
        if (compact()) {
            next = 20;
            label(digits_, {8, 46, 250, 52}, 36, c.text);
            label(title_, {8, 98, 250, 20}, 11, c.muted);
            return;
        }
        if (mode() != Mode::clock) { dc->DrawEllipse({{center.x, center.y}, radius, radius}, d.solid_brush(c.track), 6); }
        for (int i = 0; i < 60; ++i) {
            const float angle = static_cast<float>(i) * std::numbers::pi_v<float> / 30, outer = radius - (mode() == Mode::clock ? 2.f : 12.f);
            const auto point = [&](float r) { return D2D1_POINT_2F{center.x + r * std::sin(angle), center.y - r * std::cos(angle)}; };
            dc->DrawLine(point(outer - (i % 5 ? 4.f : 11.f)), point(outer), d.solid_brush(i % 5 ? c.track : c.muted), 2);
        }
        if (mode() == Mode::clock) {
            constexpr std::array<std::pair<const wchar_t*, layout::Point>, 4> numerals{{{L"12", {0, -96}}, {L"3", {97, 0}}, {L"6", {0, 96}}, {L"9", {-97, 0}}}};
            for (const auto& [text, at] : numerals) { label(text, {center.x + at.x - 20, center.y + at.y - 13, 40, 26}, 18, c.muted); }
            label(digits_, {40, 388, 320, 50}, 34, c.text);
            label(title_ == L"LOCAL TIME" ? std::wstring_view{detail_} : std::wstring_view{title_ + L"   " + detail_}, {40, 440, 320, 26}, 15, c.muted);
            return;
        }
        next = 8;
        label(title_, {95, 180, 210, 20}, 12, c.accent);
        label(digits_, {75, 198, 250, 70}, digits_.size() > 8 ? 36.f : 46.f, c.text);
        label(detail_, {85, 266, 230, 26}, 15, c.muted);
        if (mode() != Mode::stopwatch) { return; }
        // The newest laps, with the quickest and slowest marked.
        const auto& watch = state_.stopwatch;
        const auto extremes = watch.extremes();
        for (int row = 0; row < lapRows; ++row) {
            const auto skipped = firstLap_ + static_cast<std::size_t>(row);
            if (skipped >= watch.splits.size()) { break; }
            const auto i = watch.splits.size() - 1 - skipped;
            const float y = 392 + 28 * static_cast<float>(row);
            const auto mark = !extremes ? L"" : i == extremes->first ? L"   quickest" : i == extremes->second ? L"   slowest" : L"";
            label(std::format(L"Lap {}{}", i + 1, mark), {56, y, 160, 24}, 14, *mark ? c.accent : c.muted, DWRITE_TEXT_ALIGNMENT_LEADING);
            label(precise(watch.lap_time(i)), {150, y, 90, 24}, 14, c.text, DWRITE_TEXT_ALIGNMENT_TRAILING);
            label(precise(watch.splits[i]), {250, y, 94, 24}, 14, c.muted, DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
    });
}

// ---- Input

bool Clock::on_shortcut(const KeyEvent& e) {
    if (!e.down || e.alt || e.shift || (e.keyData & (1L << 30))) { return false; }
    if (e.control && e.key == VK_TAB) { show_mode(static_cast<Mode>((state_.mode + 1) % 4)); return true; }
    if (e.control) { return false; }
    if (e.key >= '1' && e.key <= '4') { show_mode(static_cast<Mode>(e.key - '1')); return true; }
    switch (e.key) {
    case 'S': primary(); return true;
    case 'L': if (mode() == Mode::stopwatch && state_.stopwatch.watch.running) { lap(); } return true;
    case 'R': if (mode() == Mode::timer || (mode() == Mode::stopwatch && !state_.stopwatch.watch.running)) { secondary(); } return true;
    case 'F': set_compact(!compact()); return true;
    default: return false;
    }
}

std::optional<LRESULT> Clock::on_message(UINT message, WPARAM w, LPARAM) {
    switch (message) {
    case WM_TIMECHANGE: {
        // The alarm follows the clock on the wall, whichever way it moved.
        SYSTEMTIME time{};
        GetLocalTime(&time);
        alarmAt_ = system_clock::now() + state_.alarm.until(since_midnight(time));
        tick();
        break;
    }
    case WM_POWERBROADCAST:
        dial(steady_clock::now());
        tick();
        break;
    case WM_SIZE:
        if (w == SIZE_RESTORED) { application().post([this, alive = lifetime_.watch()] { if (alive()) { tick(); } }); }
        break;
    case WM_EXITSIZEMOVE: store(); break;
    case WM_MOUSEWHEEL:
        if (mode() == Mode::stopwatch && state_.stopwatch.splits.size() > lapRows) {
            const auto last = state_.stopwatch.splits.size() - lapRows;
            if (GET_WHEEL_DELTA_WPARAM(w) > 0) { firstLap_ -= std::min<std::size_t>(firstLap_, 1); }
            else { firstLap_ = std::min(last, firstLap_ + 1); }
            invalidate({40, 388, 320, 90});
        }
        return 0;
    default: break;
    }
    return std::nullopt;
}
}
