#include "LensWindow.hpp"
#include <composia/Accessible.hpp>
#include <composia/ElementAccessibility.hpp>
#include <shobjidl_core.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>

using namespace composia;
using Kind = ElementLayout::Kind;

namespace lens {
namespace {
constexpr UINT frameReady = WM_APP + 210, sourceClosed = WM_APP + 211, pickerDone = WM_APP + 212;
constexpr int freezeHotkey = 1;

std::wstring zoom_text(float zoom) { return zoom < 2 && std::abs(zoom - std::round(zoom)) > .05f ? std::format(L"{:.1f}×", zoom) : std::format(L"{:.0f}×", zoom); }

// Runs a capture or drawing step and turns the two kinds of HRESULT exception into one.
template<class Step, class Failed> void attempt(Step&& step, Failed&& failed) {
    try { step(); }
    catch (const winrt::hresult_error& error) { failed(error.code()); }
    catch (const wil::ResultException& error) { failed(error.GetErrorCode()); }
}

std::filesystem::path choose_file(HWND owner, std::span<const COMDLG_FILTERSPEC> types, const wchar_t* name) {
    const auto dialog = wil::CoCreateInstance<IFileSaveDialog>(CLSID_FileSaveDialog);
    THROW_IF_FAILED(dialog->SetFileTypes(static_cast<UINT>(types.size()), types.data()));
    THROW_IF_FAILED(dialog->SetDefaultExtension(types.front().pszSpec + 2));
    THROW_IF_FAILED(dialog->SetFileName(name));
    const auto shown = dialog->Show(owner);
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) { return {}; }
    THROW_IF_FAILED(shown);
    wil::com_ptr<IShellItem> item;
    THROW_IF_FAILED(dialog->GetResult(item.put()));
    wil::unique_cotaskmem_string path;
    THROW_IF_FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, path.put()));
    return path.get();
}

std::shared_ptr<Element> spacer(float width, float grow = 0) {
    auto space = std::make_shared<Element>();
    space->set_preferred_size({width, 1});
    space->set_flex_grow(grow);
    return space;
}
}

LensWindow::LensWindow(Application& app, std::filesystem::path palette)
    : LensWindow(app, std::move(palette), std::make_shared<ui::StyleScope>(std::nullopt, ElementLayout{Kind::flex, layout::Axis::vertical})) {}

LensWindow::LensWindow(Application& app, std::filesystem::path palette, std::shared_ptr<ui::StyleScope> root)
    : ElementWindow(app, L"Composia Lens", 1140, 720, root), file_(std::move(palette)), root_(std::move(root)),
      swapChain_(app, {1, 1}, DXGI_ALPHA_MODE_IGNORE),
      sourceGone_(app, [this] { if (capture_.target_closed()) { stop(L"The captured window or monitor closed"); } }),
      feedbackEnd_(app, [this] { status_->set_feedback({}); }), supported_(ScreenCapture::supported()) {
    if (!file_.empty()) { model_.set_history(read_history(read_file(file_))); }
    build();
    connections_.push_back(on_key_preview([this](const KeyEvent& e) { return on_shortcut(e); }));
    connections_.push_back(on_destroy([this] { release(); }));
    apply_theme();
    refresh_history();
    refresh();
}

LensWindow::~LensWindow() { release(); }

void LensWindow::release() noexcept {
    if (std::exchange(released_, true)) { return; }
    lifetime_.end();
    feedbackEnd_.stop();
    if (hwnd() && following_) { UnregisterHotKey(hwnd(), freezeHotkey); }
    cancel_picker();
    close_capture();
    for (auto* frame : {&live_, &frozenA_, &frozenB_}) { frame->reset(); }
    renderer_.reset_device_resources();
    if (viewport_) { viewport_->release(); }
}

// ---- Layout

void LensWindow::build() {
    choose_ = std::make_shared<ui::Command>([this] { choose_source(); });
    stop_ = std::make_shared<ui::Command>([this] { stop(L"Capture stopped"); });
    saveImage_ = std::make_shared<ui::Command>([this] { save_image(); });
    savePalette_ = std::make_shared<ui::Command>([this] { save_palette(); });
    root_->add(build_toolbar());

    auto column = std::make_shared<Element>(ElementLayout{.kind = Kind::flex, .axis = layout::Axis::vertical, .gap = 8, .padding = layout::Insets::all(12)});
    column->set_flex_grow(1);
    viewport_ = std::make_shared<Viewport>(theme_, model_, application().compositor(), swapChain_, Viewport::Events{
        .resized = [this] { fit_swap_chain(); },
        .viewChanged = [this] { refresh_view(); },
        .hoverChanged = [this] { present(); },
        .measured = [this] { status_->invalidate(); },
        .freeze = [this] { freeze(); },
        .save = [this] { save_color(); },
        .copy = [this](ColorFormat format) { copy(format); }});
    const auto start = [this](std::wstring name, std::shared_ptr<ui::Command> command, bool first) {
        auto button = std::make_shared<ui::Button>(std::move(name), std::move(command));
        button->set_preferred_size({236, 36});
        button->set_renderer(button_renderer(&theme_, first));
        return button;
    };
    const auto pair = [](std::shared_ptr<Element> first, std::shared_ptr<Element> second) {
        auto both = std::make_shared<Element>(ElementLayout{.kind = Kind::stack, .gap = 8, .crossAlign = layout::Align::center});
        both->add(std::move(first));
        both->add(std::move(second));
        return both;
    };
    constexpr auto center = DWRITE_TEXT_ALIGNMENT_CENTER;
    launch_ = make_launch(theme_, {
        pair(caption(L"Composia Lens", {.fontSize = 20, .weight = DWRITE_FONT_WEIGHT_SEMI_BOLD, .alignment = center}, false),
            caption(supported_ ? L"Magnify, measure and pick colors from a window or the screen.\nNothing is captured until you choose." :
                L"This Windows session does not support screen capture.", {.fontSize = 12.5f, .alignment = center, .wrap = true})),
        pair(start(L"Choose a window or monitor\u2026", choose_, true),
            start(L"Follow the pointer", std::make_shared<ui::Command>([this] { follow_pointer(true); }), false)),
        caption(L"Drag to pan  \u00B7  Shift-drag to measure  \u00B7  Wheel to zoom\nSpace freezes  \u00B7  A and B store frames  \u00B7  C copies the color",
            {.fontSize = 11.5f, .alignment = center, .wrap = true})});
    viewport_->add(launch_);
    column->add(viewport_);
    status_ = std::make_shared<StatusBar>(theme_, model_);
    column->add(status_);

    auto body = std::make_shared<Element>(ElementLayout{Kind::flex, layout::Axis::horizontal});
    body->set_flex_grow(1);
    body->add(column);
    body->add(build_inspector());
    root_->add(body);
}

std::shared_ptr<composia::Text> LensWindow::caption(std::wstring text, composia::Text::Style style, bool muted) {
    style.vertical = DWRITE_PARAGRAPH_ALIGNMENT_CENTER;
    return captions_.emplace_back(std::make_shared<composia::Text>(std::move(text)), std::move(style), muted).text;
}

std::shared_ptr<Element> LensWindow::build_toolbar() {
    auto bar = make_panel(theme_, {.kind = Kind::flex, .axis = layout::Axis::horizontal, .gap = 6,
        .padding = {12, 9, 12, 10}, .crossAlign = layout::Align::center}, true);
    bar->set_preferred_size({0, 52});
    const auto dress = [&](auto control, float width, std::wstring tip, bool primary = false) {
        control->set_preferred_size({width, 32});
        control->set_tooltip(std::move(tip));
        control->set_renderer(button_renderer(&theme_, primary));
        bar->add(control);
        return control;
    };
    const auto button = [&](std::wstring name, std::function<void()> action, float width, std::wstring tip) {
        return dress(std::make_shared<ui::Button>(std::move(name), std::move(action)), width, std::move(tip));
    };
    // A toggle shows the model's state, so refresh() sets it without running the command.
    const auto toggle = [&](std::wstring name, float width, std::wstring tip, std::function<void(bool)> action) {
        auto control = dress(std::make_shared<ui::Toggle>(std::move(name)), width, std::move(tip));
        connections_.push_back(control->on_change([this, action = std::move(action)](bool on) { if (!refreshing_) { action(on); refresh(); } }));
        return control;
    };
    dress(std::make_shared<ui::Button>(L"Choose\u2026", choose_), 84, L"Pick a window or monitor (Ctrl+O)", true);
    follow_ = toggle(L"Follow", 66, L"Magnify what is under the pointer (P)", [this](bool on) { follow_pointer(on); });
    dress(std::make_shared<ui::Button>(L"Stop", stop_), 54, L"Stop capturing");
    bar->add(spacer(4));
    freeze_ = toggle(L"Freeze", 68, L"Freeze or resume (Space or F, or Ctrl+Alt+Space while following)", [this](bool) { freeze(); });
    storeA_ = button(L"Store A", [this] { store(true); }, 68, L"Keep this frame in slot A (A)");
    storeB_ = button(L"Store B", [this] { store(false); }, 68, L"Keep this frame in slot B (B)");
    compare_ = toggle(L"Compare", 76, L"Compare the slots side by side (V)", [this](bool) { compare(); });
    bar->add(spacer(4));
    measure_ = toggle(L"Measure", 76, L"Drag to measure in pixels (M, or hold Shift)", [this](bool on) { set_measuring(on); });
    grid_ = toggle(L"Grid", 52, L"Show the pixel grid (G)", [this](bool on) { model_.set_show_grid(on); present(); });
    dress(std::make_shared<ui::Button>(L"Save image\u2026", saveImage_), 96, L"Save the frame on view as a PNG (Ctrl+S)");
    bar->add(spacer(8, 1));
    zoomOut_ = button(L"\u2212", [this] { model_.zoom_step(-1); refresh_view(); }, 32, L"Zoom out (\u2212)");
    zoom_ = std::make_shared<ui::Slider>(L"Magnification", LensModel::minZoom, LensModel::maxZoom, LensModel::defaultZoom, 1, 4);
    zoom_->set_preferred_size({96, 32});
    zoom_->set_track_inset(9);
    zoom_->set_renderer(slider_renderer(&theme_));
    connections_.push_back(zoom_->on_change([this](double value) { if (!refreshing_) { model_.set_zoom(static_cast<float>(value)); refresh_view(); } }));
    bar->add(zoom_);
    zoomIn_ = button(L"+", [this] { model_.zoom_step(1); refresh_view(); }, 32, L"Zoom in (+)");
    zoomText_ = caption(zoom_text(model_.zoom()), {.fontSize = 12, .weight = DWRITE_FONT_WEIGHT_SEMI_BOLD, .alignment = DWRITE_TEXT_ALIGNMENT_CENTER}, false);
    zoomText_->set_preferred_size({38, 32});
    bar->add(zoomText_);
    return bar;
}

std::shared_ptr<Element> LensWindow::build_inspector() {
    auto side = make_panel(theme_, {.kind = Kind::flex, .axis = layout::Axis::vertical, .gap = 10, .padding = {14, 12, 14, 12}}, false);
    side->set_preferred_size({310, 0});
    card_ = std::make_shared<SwatchCard>(theme_, model_);
    side->add(card_);
    auto values = std::make_shared<Element>(ElementLayout{.kind = Kind::stack, .gap = 6});
    for (const auto& [format, tag, tip] : {std::tuple{ColorFormat::hex, L"HEX", L"Copy as HEX (C)"}, {ColorFormat::rgb, L"RGB", L"Copy as RGB (Ctrl+Shift+C)"},
             {ColorFormat::hsl, L"HSL", L"Copy as HSL (Ctrl+Alt+C)"}}) {
        auto row = std::make_shared<ui::Button>(std::wstring{L"Copy "} + tag, [this, format = format] { copy(format); });
        row->set_preferred_size({0, 34});
        row->set_tooltip(tip);
        row->set_renderer(copy_renderer(&theme_, &model_, format, tag));
        values->add(row);
        copies_.push_back(std::move(row));
    }
    side->add(values);

    const composia::Text::Style heading{.fontSize = 11.5f, .weight = DWRITE_FONT_WEIGHT_SEMI_BOLD};
    auto title = caption(L"Stored frames", heading);
    title->set_preferred_size({0, 18});
    side->add(title);
    auto slots = std::make_shared<Element>(ElementLayout{.kind = Kind::flex, .axis = layout::Axis::horizontal, .gap = 6});
    slots->set_preferred_size({0, 48});
    for (const bool a : {true, false}) {
        auto slot = std::make_shared<ui::Button>(a ? L"View slot A" : L"View slot B", [this, a] { view(a); });
        slot->set_flex_grow(1);
        slot->set_preferred_size({0, 48});
        slot->set_renderer(slot_renderer(&theme_, &model_, a));
        slots->add(slot);
        (a ? slotA_ : slotB_) = std::move(slot);
    }
    const auto small_button = [this](std::wstring name, std::function<void()> action, layout::Size size, std::wstring tip) {
        auto control = std::make_shared<ui::Button>(std::move(name), std::move(action));
        control->set_preferred_size(size);
        control->set_tooltip(std::move(tip));
        control->set_renderer(button_renderer(&theme_));
        return control;
    };
    swap_ = small_button(L"\u21C4", [this] { swap(); }, {36, 48}, L"Swap the slots (X)");
    auto described = *swap_->accessibility();
    described.helpText = L"Swap slots A and B";
    swap_->set_accessibility(std::move(described));
    slots->add(swap_);
    side->add(slots);

    auto header = std::make_shared<Element>(ElementLayout{.kind = Kind::flex, .axis = layout::Axis::horizontal, .gap = 6, .crossAlign = layout::Align::center});
    header->set_preferred_size({0, 28});
    historyHeading_ = caption(L"Colors", heading);
    historyHeading_->set_preferred_size({0, 24});
    historyHeading_->set_flex_grow(1);
    header->add(historyHeading_);
    save_ = small_button(L"Add", [this] { save_color(); }, {44, 26}, L"Keep the sampled color (S)");
    header->add(save_);
    auto exportButton = std::make_shared<ui::Button>(L"Export\u2026", savePalette_);
    exportButton->set_preferred_size({64, 26});
    exportButton->set_tooltip(L"Save the colors as text, CSS or a GIMP palette");
    exportButton->set_renderer(button_renderer(&theme_));
    header->add(exportButton);
    clear_ = small_button(L"Clear", [this] { model_.clear_history(); keep_history(); refresh(); feedback(L"Colors cleared"); }, {50, 26}, L"Remove every kept color");
    header->add(clear_);
    side->add(header);

    history_ = std::make_shared<ui::List>(L"Colors", ui::Items{}, 38.f, 120.f);
    history_->set_flex_grow(1);
    history_->set_preferred_size({0, 0});
    history_->set_reserve_scrollbar_gutter(true);
    history_->set_renderer(history_renderer(&theme_, &model_));
    history_->set_row_renderer(history_row_renderer(&theme_, &model_));
    connections_.push_back(history_->on_activate([this](std::size_t row) { if (row < model_.history().size()) { copy_text(format_hex(model_.history()[row].color)); } }));
    side->add(history_);
    return side;
}

void LensWindow::apply_theme() {
    theme_ = LensTheme::from(application().appearance());
    root_->set_tokens(theme_.controls);
    elements().set_background(theme_.window);
    set_dark_title_bar(theme_.dark);
    set_dark_tooltips(theme_.dark);
    for (const auto& [text, style, muted] : captions_) {
        auto look = style;
        look.fontSize *= theme_.textScale;
        look.foreground = muted ? theme_.muted : theme_.text;
        text->set_style(std::move(look));
    }
    viewport_->sync();
    present();
}

void LensWindow::refresh() {
    refreshing_ = true;
    const auto done = wil::scope_exit([&] { refreshing_ = false; });
    const bool ready = !picking_ && !closeAfterPick_, frame = model_.mode() != ViewMode::empty;
    choose_->enabled.set(supported_ && ready);
    stop_->enabled.set(capture_.active() && ready);
    saveImage_->enabled.set(frame);
    follow_->set_enabled(supported_ && ready);
    follow_->set_checked(following_);
    freeze_->set_enabled(ready && (model_.mode() == ViewMode::live || (model_.frozen() && model_.has_live_frame())));
    freeze_->set_checked(model_.frozen());
    storeA_->set_enabled(ready && frame);
    storeB_->set_enabled(ready && frame);
    compare_->set_enabled(ready && model_.can_compare());
    compare_->set_checked(model_.mode() == ViewMode::compare_ab);
    measure_->set_enabled(frame);
    grid_->set_checked(model_.show_grid());
    slotA_->set_enabled(model_.slot_a().populated);
    slotB_->set_enabled(model_.slot_b().populated);
    swap_->set_enabled(model_.slot_a().populated || model_.slot_b().populated);
    slotA_->invalidate();
    slotB_->invalidate();
    zoom_->set_enabled(frame);
    zoom_->set_value(model_.zoom());
    zoomOut_->set_enabled(frame && model_.zoom() > LensModel::minZoom + .01f);
    zoomIn_->set_enabled(frame && model_.zoom() < LensModel::maxZoom - .01f);
    zoomText_->set_text(zoom_text(model_.zoom()));
    clear_->set_enabled(!model_.history().empty());
    savePalette_->enabled.set(!model_.history().empty());
    viewport_->show_picture(frame);
    launch_->set_collapsed(frame);
    refresh_color();
    status_->invalidate();
    watch_frames();
}

void LensWindow::refresh_color() {
    const bool color = model_.primary_color().has_value();
    for (const auto& row : copies_) { row->set_enabled(color); row->invalidate(); }
    save_->set_enabled(color);
    card_->invalidate();
    viewport_->sync();
}

void LensWindow::refresh_view() {
    sample();
    refresh();
    present();
}

void LensWindow::refresh_history() {
    const auto count = model_.history().size();
    history_->set_items({count, [this](std::size_t i) {
        const auto& [color, pixel, source] = model_.history()[i];
        return std::format(L"{}, {}, {}", format_hex(color), pixel.x, pixel.y);
    }});
    historyHeading_->set_text(count ? std::format(L"Colors ({})", count) : L"Colors");
}

void LensWindow::keep_history() {
    refresh_history();
    if (file_.empty()) { return; }
    // A worker writes, after the write before it has finished.
    keeper_ = std::jthread{[file = file_, bytes = write_history(model_.history())] { (void)write_file(file, bytes); }};
}

// ---- Capture

void LensWindow::close_capture() noexcept {
    sourceGone_.stop();
    frames_.revoke();
    closed_.revoke();
    queued_.reset();
    capture_.close();
}

// The frame pool runs on a worker. Never hand it a window object or queue more
// than one wake-up. A frozen view still needs to hear when its source closes.
void LensWindow::watch_frames() {
    if (released_ || !capture_.active()) { return; }
    const auto handle = hwnd();
    if (!closed_) {
        closed_ = capture_.item().Closed(winrt::auto_revoke, [handle](auto&&, auto&&) noexcept { PostMessageW(handle, sourceClosed, 0, 0); });
    }
    if (IsIconic(handle) || (!awaitingFrame_ && model_.mode() != ViewMode::live)) {
        frames_.revoke();
        queued_.reset();
    } else if (!frames_ && !needsDevice_) {
        queued_ = std::make_shared<std::atomic_bool>(true);
        frames_ = capture_.frame_pool().FrameArrived(winrt::auto_revoke, [handle, queued = queued_](auto&&, auto&&) noexcept {
            if (!queued->exchange(true) && !PostMessageW(handle, frameReady, 0, 0)) { *queued = false; }
        });
        // The first frame may have arrived before registration.
        PostMessageW(handle, frameReady, 0, 0);
    }
}

void LensWindow::choose_source() {
    if (!supported_ || picking_ || closeAfterPick_ || !hwnd()) { return; }
    follow_pointer(false);
    attempt([&] {
        picker_ = capture::GraphicsCapturePicker{};
        THROW_IF_FAILED(picker_.as<IInitializeWithWindow>()->Initialize(hwnd()));
        picking_ = picker_.PickSingleItemAsync();
        picking_.Completed([handle = hwnd()](auto&&, auto) noexcept { PostMessageW(handle, pickerDone, 0, 0); });
        status_->set_notice(L"Waiting for your choice\u2026");
        refresh();
    }, [&](HRESULT error) { failed(error); });
}

void LensWindow::picked() {
    using winrt::Windows::Foundation::AsyncStatus;
    if (!picking_ || picking_.Status() == AsyncStatus::Started) { return; }
    const auto operation = std::exchange(picking_, nullptr);
    const auto finish = wil::scope_exit([&] { operation.Close(); });
    picker_ = nullptr;
    status_->set_notice({});
    refresh();
    if (closeAfterPick_) { PostMessageW(hwnd(), WM_CLOSE, 0, 0); return; }
    attempt([&] {
        if (operation.Status() != AsyncStatus::Completed) { return; }
        if (const auto item = operation.GetResults()) { start_capture(item); }
    }, [&](HRESULT error) { failed(error); });
}

void LensWindow::cancel_picker() noexcept {
    const auto operation = std::exchange(picking_, nullptr);
    picker_ = nullptr;
    try { if (operation) { operation.Cancel(); } } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}

bool LensWindow::start_capture(const capture::GraphicsCaptureItem& item) {
    if (!item || !supported_ || picking_ || closeAfterPick_) { return false; }
    bool started{};
    attempt([&] {
        close_capture();
        live_.reset();
        model_.clear_live_capture();
        sample();
        capture_.start(item, application().graphics().d3d_device().get());
        needsDevice_ = false;
        awaitingFrame_ = started = true;
        status_->set_notice(L"Starting capture\u2026");
        refresh();
        if (!following_) { focus_element(*viewport_); }
    }, [&](HRESULT error) { failed(error); });
    return started;
}

void LensWindow::follow_pointer(bool on) {
    if (on == following_ || (on && (!supported_ || picking_))) { return; }
    following_ = on;
    monitor_ = nullptr;
    if (on) {
        // The pointer is usually over another program, which has the keyboard.
        RegisterHotKey(hwnd(), freezeHotkey, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_SPACE);
        POINT pointer{};
        GetCursorPos(&pointer);
        capture_monitor(MonitorFromPoint(pointer, MONITOR_DEFAULTTONEAREST));
    } else { UnregisterHotKey(hwnd(), freezeHotkey); }
    seen_ = {};
    SetWindowPos(hwnd(), following_ ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    refresh();
}

void LensWindow::capture_monitor(HMONITOR monitor) {
    monitor_ = monitor;
    attempt([&] {
        const auto interop = winrt::get_activation_factory<capture::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
        capture::GraphicsCaptureItem item{nullptr};
        THROW_IF_FAILED(interop->CreateForMonitor(monitor, winrt::guid_of<capture::GraphicsCaptureItem>(), winrt::put_abi(item)));
        if (!start_capture(item)) { following_ = false; }
    }, [&](HRESULT error) { failed(error); });
}

// Moving the pointer changes the screen, so each capture frame is the moment to look. Nothing polls.
void LensWindow::track_pointer() {
    POINT pointer{};
    if (!following_ || model_.mode() != ViewMode::live || !GetCursorPos(&pointer)) { return; }
    // Over this window, hold the last place so its controls can be used.
    if (GetAncestor(WindowFromPoint(pointer), GA_ROOT) == hwnd()) { return; }
    const auto monitor = MonitorFromPoint(pointer, MONITOR_DEFAULTTONEAREST);
    if (monitor != monitor_) { capture_monitor(monitor); return; }
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) { return; }
    model_.clear_measurement();
    model_.center_on_pixel({pointer.x - info.rcMonitor.left, pointer.y - info.rcMonitor.top});
}

// Drawing changes the monitor too, and brings another frame. Drawing only what differs ends
// that exchange, so a still screen leaves Lens asleep.
bool LensWindow::same_picture() {
    if (!following_ || model_.mode() != ViewMode::live) { return false; }
    const auto dips = viewport_->picture_size();
    const FloatSize size{dips.width, dips.height};
    const auto from = model_.dip_to_source({0, 0}, size), to = model_.dip_to_source({size.width, size.height}, size);
    LensRenderer::Pixels now;
    application().render([&] {
        auto& graphics = application().graphics();
        if (live_.valid()) {
            now = LensRenderer::read_frame(graphics.d3d_device().get(), graphics.d3d_context().get(), live_, {static_cast<LONG>(std::floor(from.x)),
                static_cast<LONG>(std::floor(from.y)), static_cast<LONG>(std::ceil(to.x)), static_cast<LONG>(std::ceil(to.y))});
        }
    });
    const bool same = now == seen_ && from.x == seenAt_.x && from.y == seenAt_.y;
    seen_ = std::move(now);
    seenAt_ = from;
    return same;
}

void LensWindow::stop(std::wstring notice) {
    if (following_) { follow_pointer(false); }
    close_capture();
    needsDevice_ = awaitingFrame_ = false;
    live_.reset();
    model_.clear_live_capture();
    status_->set_notice(std::move(notice));
    sample();
    refresh();
    present();
}

void LensWindow::failed(HRESULT) { stop(L"Capture is unavailable. Try another window or monitor."); }

void LensWindow::next_frame() {
    if (inFrame_ || released_ || !capture_.active() || !hwnd() || IsIconic(hwnd()) ||
        (model_.mode() != ViewMode::live && !awaitingFrame_ && !needsDevice_)) { return; }
    inFrame_ = true;
    const auto finish = wil::scope_exit([&] { inFrame_ = false; });
    bool taken{};
    IntSize size{};
    std::wstring name;
    application().render([&] {
        attempt([&] {
            if (needsDevice_) {
                frames_.revoke();
                closed_.revoke();
                capture_.recreate(application().graphics().d3d_device().get());
                needsDevice_ = false;
                awaitingFrame_ = true;
                watch_frames();
                status_->set_notice({});
            }
            if (model_.mode() == ViewMode::live || awaitingFrame_) { taken = take_frame(size, name); }
        }, [&](HRESULT error) {
            if (application().graphics().is_device_loss(error)) { throw; }
            failed(error);
        });
    });
    if (!taken || !live_.valid()) { return; }
    const bool first = std::exchange(awaitingFrame_, false), resized = model_.live_size() != size;
    const auto before = model_.primary_color();
    model_.on_live_frame(size, name);
    if (first) {
        model_.set_mode(ViewMode::live);
        status_->set_notice({});
    }
    track_pointer();
    if (awaitingFrame_ || (!first && !resized && same_picture())) { return; }   // It moved to another monitor, or has nothing new.
    sample();
    if (first || resized) {
        refresh();
        fit_swap_chain();
    } else {
        if (before != model_.primary_color()) { refresh_color(); }
        if (following_) { status_->invalidate(); }
    }
    present();
}

bool LensWindow::take_frame(IntSize& size, std::wstring& name) {
    const auto frame = capture_.next_frame();
    if (!frame) { return false; }
    const auto release = wil::scope_exit([&] { frame.Close(); });
    const auto content = frame.ContentSize();
    if (content.Width <= 0 || content.Height <= 0) { return false; }
    wil::com_ptr<ID3D11Texture2D> source;
    THROW_IF_FAILED(frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>()->GetInterface(IID_PPV_ARGS(source.put())));
    auto& graphics = application().graphics();
    wil::com_ptr<ID3D11Device> device;
    source->GetDevice(device.put());
    if (device.query<IUnknown>().get() != graphics.d3d_device().query<IUnknown>().get()) { needsDevice_ = true; return false; }
    size = {content.Width, content.Height};
    LensRenderer::copy_subregion(device.get(), graphics.d3d_context().get(), source.get(), size, live_);
    if (awaitingFrame_) { name = capture_.item().DisplayName(); }
    return true;
}

// ---- Frames

const GpuFrame* LensWindow::primary() const noexcept {
    const GpuFrame* frame = model_.mode() == ViewMode::live ? &live_ : model_.mode() == ViewMode::frozen_b ? &frozenB_ : model_.mode() == ViewMode::empty ? nullptr : &frozenA_;
    return frame && frame->valid() ? frame : nullptr;
}
const GpuFrame* LensWindow::secondary() const noexcept { return model_.mode() == ViewMode::compare_ab && frozenB_.valid() ? &frozenB_ : nullptr; }

void LensWindow::freeze() {
    if (model_.mode() == ViewMode::live) {
        store(true);
        if (!frozenA_.valid()) { return; }
        model_.set_mode(ViewMode::frozen_a);
        feedback(L"Frozen in slot A");
    } else if (model_.frozen() && model_.has_live_frame()) {
        model_.set_mode(ViewMode::live);
        feedback(L"Live again");
    } else { return; }
    refresh_view();
}

void LensWindow::store(bool slotA) {
    const auto* source = primary();
    if (!source) { return; }
    const std::wstring name = source == &live_ ? model_.live_source_name() : source == &frozenA_ ? model_.slot_a().sourceName : model_.slot_b().sourceName;
    auto& slot = slotA ? frozenA_ : frozenB_;
    if (source != &slot) {
        // A device loss empties every frame. The retry then has nothing to copy.
        application().render([&] {
            auto& graphics = application().graphics();
            if (source->valid()) { LensRenderer::clone_frame(graphics.d3d_device().get(), graphics.d3d_context().get(), *source, slot); }
        });
    }
    if (!slot.valid()) { return; }
    if (slotA) { model_.store_slot_a(slot.size, name); } else { model_.store_slot_b(slot.size, name); }
    feedback(slotA ? L"Stored in slot A" : L"Stored in slot B");
    refresh_view();
}

void LensWindow::view(bool slotA) { if (model_.set_mode(slotA ? ViewMode::frozen_a : ViewMode::frozen_b)) { refresh_view(); } }
void LensWindow::compare() { if (model_.toggle_compare()) { refresh_view(); } }
void LensWindow::swap() {
    if (!model_.swap_slots()) { return; }
    std::swap(frozenA_, frozenB_);
    feedback(L"Slots swapped");
    refresh_view();
}

void LensWindow::sample() {
    std::optional<RgbColor> a, b;
    const auto pixel = model_.inspected_pixel();
    if (primary()) {
        application().render([&] {
            a.reset();
            b.reset();
            auto& graphics = application().graphics();
            const auto read = [&](const GpuFrame* frame) {
                return frame ? renderer_.sample_pixel(graphics.d3d_device().get(), graphics.d3d_context().get(), graphics.generation(), *frame, pixel) : std::nullopt;
            };
            a = read(primary());
            b = read(secondary());
        });
    }
    // The shader displays opaque RGB. At a size mismatch only B may cover this pixel.
    if (a) { a->a = 255; }
    if (b) { b->a = 255; }
    if (!a) { std::swap(a, b); }
    model_.set_sampled_colors(a, b);
}

void LensWindow::fit_swap_chain() {
    if (released_ || !hwnd() || IsIconic(hwnd()) || !viewport_) { return; }
    const auto size = viewport_->picture_size();
    if (size.width < 1 || size.height < 1) { return; }
    const SIZE pixels{std::max(1L, std::lround(size.width * scale())), std::max(1L, std::lround(size.height * scale()))};
    if (pixels.cx != swapChain_.size().cx || pixels.cy != swapChain_.size().cy) {
        swapChain_.resize(pixels);
        presentPending_ = true;
    }
    if (presentPending_) { present(); }
}

void LensWindow::present() {
    if (released_ || !hwnd() || IsIconic(hwnd()) || !primary()) { return; }
    const RenderParams params{.center = model_.center(), .inspectPixel = model_.inspected_pixel(), .hoverPixel = model_.hover_pixel(), .zoom = model_.zoom(),
        .dpiScale = scale(), .splitRatio = model_.split_ratio(), .showGrid = model_.show_grid(), .compareMode = secondary() != nullptr,
        .darkTheme = theme_.dark, .highContrast = theme_.highContrast, .accentRgb = theme_.controls.accent};
    swapChain_.present([&](ID3D11RenderTargetView* target, ID3D11Texture2D*) {
        auto& graphics = application().graphics();
        if (const auto* frame = primary()) {
            renderer_.draw(graphics.d3d_device().get(), graphics.d3d_context().get(), graphics.generation(), target, swapChain_.size(), frame, secondary(), params);
        }
    });
    presentPending_ = !primary();
}

// ---- Colors and files

void LensWindow::set_measuring(bool on) {
    viewport_->set_measuring(on);
    if (!on) { model_.clear_measurement(); }
    viewport_->sync();
    status_->invalidate();
}

void LensWindow::copy(ColorFormat format) {
    const auto color = model_.primary_color();
    if (!color) { return; }
    if (model_.record_current_swatch()) { keep_history(); refresh(); }
    copy_text(format_color(*color, format));
}

void LensWindow::copy_text(const std::wstring& text) {
    const bool copied = [&] {
        if (!hwnd() || !OpenClipboard(hwnd())) { return false; }
        const auto close = wil::scope_exit([] { CloseClipboard(); });
        const auto bytes = (text.size() + 1) * sizeof(wchar_t);
        wil::unique_hglobal memory{GlobalAlloc(GMEM_MOVEABLE, bytes)};
        auto* locked = memory ? GlobalLock(memory.get()) : nullptr;
        if (!locked) { return false; }
        std::memcpy(locked, text.c_str(), bytes);
        GlobalUnlock(memory.get());
        if (!EmptyClipboard() || !SetClipboardData(CF_UNICODETEXT, memory.get())) { return false; }
        memory.release();   // Windows owns it now.
        return true;
    }();
    feedback(copied ? L"Copied " + text : L"Another program is using the clipboard");
}

void LensWindow::save_color() {
    if (!model_.primary_color()) { return; }
    const auto hex = format_hex(*model_.primary_color());
    const bool added = model_.record_current_swatch();
    if (added) { keep_history(); }
    refresh();
    feedback(added ? L"Kept " + hex : hex + L" is already on top");
}

void LensWindow::save_image(std::filesystem::path path) {
    if (!primary()) { return; }
    // Keep the frame that was on view when the command ran, not the one the dialog closes on.
    LensRenderer::Pixels pixels;
    IntSize size{};
    application().render([&] {
        auto& graphics = application().graphics();
        const auto* frame = primary();
        if (!frame) { return; }
        size = frame->size;
        pixels = LensRenderer::read_frame(graphics.d3d_device().get(), graphics.d3d_context().get(), *frame);
    });
    if (size.empty()) { return; }
    constexpr COMDLG_FILTERSPEC types[]{{L"PNG image", L"*.png"}};
    if (path.empty()) { path = choose_file(hwnd(), types, L"Lens.png"); }
    if (path.empty()) { return; }
    feedback(L"Saving\u2026");
    writer_ = std::jthread{[&app = application(), path, size, pixels = std::move(pixels),
                            done = lifetime_.guard([this, name = path.filename().wstring()](bool saved) { feedback(saved ? L"Saved " + name : L"The image could not be saved there"); })]() mutable {
        bool saved{};
        try {
            const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
            write_png(path, size, pixels.bytes, pixels.stride);
            saved = true;
        } catch (...) { LOG_CAUGHT_EXCEPTION(); }
        app.post([done = std::move(done), saved]() mutable { done(saved); });
    }};
}

void LensWindow::save_palette(std::filesystem::path path) {
    if (model_.history().empty()) { return; }
    constexpr COMDLG_FILTERSPEC types[]{{L"Text", L"*.txt"}, {L"CSS custom properties", L"*.css"}, {L"GIMP palette", L"*.gpl"}};
    if (path.empty()) { path = choose_file(hwnd(), types, L"Palette.txt"); }
    if (path.empty()) { return; }
    feedback(write_file(path, write_palette(model_.history(), path)) ? L"Saved " + path.filename().wstring() : L"The colors could not be saved there");
}

void LensWindow::feedback(std::wstring text) {
    announce(automation_provider(), text, L"lens");
    status_->set_feedback(std::move(text));
    feedbackEnd_.start(std::chrono::milliseconds{2400});
}

// ---- Input

bool LensWindow::on_shortcut(const KeyEvent& e) {
    if (!e.down || picking_ || closeAfterPick_) { return false; }
    const bool frame = model_.mode() != ViewMode::empty;
    if (e.control) {
        if (e.key == 'C') { copy(e.alt ? ColorFormat::hsl : e.shift ? ColorFormat::rgb : ColorFormat::hex); return true; }
        if (e.alt) { return false; }
        if (e.key == 'O') { choose_source(); return true; }
        if (e.key == 'S') { save_image(); return true; }
        return false;
    }
    if (e.alt) { return false; }
    switch (e.key) {
    case 'C': copy(e.shift ? ColorFormat::rgb : ColorFormat::hex); return true;
    case 'P': follow_pointer(!following_); return true;
    case 'F': freeze(); return true;
    case 'G': model_.toggle_grid(); refresh(); present(); return true;
    case 'M': measure_->set_checked(!measure_->checked()); return true;
    case 'A': store(true); return true;
    case 'B': store(false); return true;
    case 'V': compare(); return true;
    case 'X': swap(); return true;
    case 'S': save_color(); return true;
    case VK_OEM_4: case VK_OEM_6:
        if (model_.mode() != ViewMode::compare_ab) { return false; }
        model_.nudge_split(e.key == VK_OEM_4 ? -.05f : .05f);
        refresh_view();
        return true;
    case VK_ESCAPE:
        if (frame && model_.measurement()) { model_.clear_measurement(); viewport_->sync(); status_->invalidate(); return true; }
        if (model_.mode() == ViewMode::compare_ab) { compare(); return true; }
        return false;
    default: return false;
    }
}

void LensWindow::on_paint() {
    ElementWindow::on_paint();
    if (presentPending_) { present(); }
}

void LensWindow::on_resize() {
    ElementWindow::on_resize();
    if (!viewport_) { return; }
    watch_frames();
    if (needsDevice_) { PostMessageW(hwnd(), frameReady, 0, 0); }
    fit_swap_chain();
}

void LensWindow::on_graphics_recreated() {
    for (auto* frame : {&live_, &frozenA_, &frozenB_}) { frame->reset(); }
    renderer_.reset_device_resources();
    model_.clear_gpu_frames();
    awaitingFrame_ = needsDevice_ = capture_.active();
    presentPending_ = true;
    if (needsDevice_) { PostMessageW(hwnd(), frameReady, 0, 0); }
    status_->set_notice(needsDevice_ ? L"The graphics device was replaced. Resuming\u2026" : L"The graphics device was replaced");
    refresh();
}

void LensWindow::on_appearance_changed() { apply_theme(); }

std::optional<LRESULT> LensWindow::on_message(UINT message, WPARAM w, LPARAM l) {
    if (message == sourceClosed || (message == frameReady && capture_.target_closed())) {
        // Closing the session immediately after the item disappears can block
        // inside GraphicsCaptureSession::Close. Give Windows time to finish
        // delivering Closed. The one-shot rechecks the current source.
        if (!released_ && capture_.target_closed() && !sourceGone_.running()) { sourceGone_.start(std::chrono::milliseconds{30}); }
        return 0;
    }
    switch (message) {
    case pickerDone: picked(); return 0;
    case frameReady:
        if (queued_) { *queued_ = false; }
        next_frame();
        return 0;
    case WM_HOTKEY: if (w == freezeHotkey) { freeze(); } return 0;
    case WM_GETMINMAXINFO: {
        const int dots = static_cast<int>(hwnd() ? dpi() : GetDpiForSystem());
        reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {MulDiv(1080, dots, 96), MulDiv(560, dots, 96)};
        return 0;
    }
    case WM_CLOSE:
        if (!picking_) { break; }
        closeAfterPick_ = true;
        close_capture();
        status_->set_notice(L"Close the capture picker to finish");
        refresh();
        return 0;
    default: break;
    }
    return ElementWindow::on_message(message, w, l);
}
}
