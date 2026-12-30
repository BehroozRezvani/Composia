// Window::set_synchronized_resize: the content of a new size comes before the size itself.
#include <composia/ElementWindow.hpp>
#include <composia/HostedWindow.hpp>
#include <composia/NativeControl.hpp>
#include <composia/PopupWindow.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include "support/TestSupport.hpp"
#include "TestHooks.hpp"
#include <algorithm>
#include <array>
#include <functional>
#include <vector>

using namespace composia;
using testing::require;

namespace {
bool same(SIZE a, SIZE b) { return a.cx == b.cx && a.cy == b.cy; }

SIZE applied(HWND hwnd) {
    RECT box{};
    THROW_IF_WIN32_BOOL_FALSE(GetClientRect(hwnd, &box));
    return {box.right, box.bottom};
}

void change(HWND hwnd, SIZE by) {
    RECT box{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(hwnd, &box));
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(hwnd, nullptr, 0, 0, box.right - box.left + by.cx, box.bottom - box.top + by.cy,
        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
}

// Runs a function each time a size has waited for the compositor.
struct Waiting {
    explicit Waiting(std::function<void()> action) { detail::onFrameAwaited = std::move(action); }
    ~Waiting() { detail::onFrameAwaited = {}; }
    Waiting(const Waiting&) = delete;
    Waiting& operator=(const Waiting&) = delete;
};

// Notes what it is told and has drawn of each size.
class Sheet final : public ElementWindow {
public:
    explicit Sheet(Application& app, Frame frame = Frame::standard, std::shared_ptr<Element> root = std::make_shared<Element>())
        : ElementWindow(app, L"Sheet", 320, 200, std::move(root), Options{.style = {}, .frame = frame}) {}

    struct Resize { SIZE told{}, applied{}; bool maximized{}; };
    struct Arrival { SIZE drawn{}; bool committed{}; };
    std::vector<Resize> resizes;
    std::vector<Arrival> arrivals;   // When Windows has applied a size
    std::vector<SIZE> paints;
    std::function<void()> resizing, painting, arriving;

    void settle() {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) { DispatchMessageW(&message); }
        if (hwnd()) { UpdateWindow(hwnd()); }
        rethrow_callback_error();
    }
    void forget() { resizes.clear(); arrivals.clear(); paints.clear(); }
    [[nodiscard]] SIZE drawn() {
        const auto size = composition_target().logical_size();
        return {std::lround(size.x * scale()), std::lround(size.y * scale())};
    }

private:
    void on_resize() override {
        resizes.push_back({client_pixels(), applied(hwnd()), IsZoomed(hwnd()) != FALSE});
        ElementWindow::on_resize();
        if (const auto act = resizing) { act(); }   // A copy, as it may replace itself.
    }
    void on_paint() override {
        paints.push_back(client_pixels());
        ElementWindow::on_paint();
        application().graphics().mark_virtual_update();   // Until the next commit
        if (const auto act = painting) { act(); }
    }
    std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override {
        if (message == WM_SIZE && wparam != SIZE_MINIMIZED) {
            arrivals.push_back({drawn(), !application().graphics().virtual_update_pending()});
            if (const auto act = arriving) { act(); }
        }
        return ElementWindow::on_message(message, wparam, lparam);
    }
};

// Runs a function once, after its next layout.
struct Reader final : Element {
    Reader() { observe_layout(true); }
    std::function<void()> laidOut;
    void on_layout_updated() override { if (const auto act = std::exchange(laidOut, {})) { act(); } }
};

int content(const testing::Options& options) {
    Application app{options.warp};
    for (const auto frame : {Window::Frame::standard, Window::Frame::extended, Window::Frame::resizable_borderless}) {
        Sheet sheet{app, frame};
        const auto hwnd = sheet.hwnd();
        sheet.show(SW_SHOWNOACTIVATE);
        sheet.settle();
        const auto check = [&](const std::function<void()>& act, bool ahead, bool fit = false) {
            sheet.forget();
            const auto before = applied(hwnd);
            const auto maximized = IsZoomed(hwnd);
            std::vector<Sheet::Resize> waits;   // What was drawn then, and the size of the window
            bool committed{};
            const Waiting waiting{[&] {
                waits.push_back({sheet.drawn(), applied(hwnd)});
                committed = committed || !app.graphics().virtual_update_pending();
            }};
            act();
            const auto after = applied(hwnd);
            require(waits.size() == (ahead ? 1 : 0) && (!ahead || (same(waits.front().told, after) && same(waits.front().applied, before) && !committed)),
                "The wait was not between the content and its commit");
            require(!same(before, after) && sheet.resizes.size() == 1 && sheet.arrivals.size() == 1, "A size was not announced once");
            const auto& resize = sheet.resizes.front();
            const auto& arrival = sheet.arrivals.front();
            require(same(resize.told, after) && same(resize.applied, ahead ? before : after), "The window was told a size too early or too late");
            require(resize.maximized == (IsZoomed(hwnd) != FALSE), "The window was told another state than its next one");
            require(same(arrival.drawn, after) == ahead && (!ahead || arrival.committed), "The content did not come before the size");
            require(sheet.paints.size() == (ahead ? 1 : 0), "The content was painted more than once before the size");
            sheet.settle();
            const auto& target = sheet.composition_target();
            const auto units = fit ? 1.0f / sheet.scale() : 0.0f;
            const auto size = fit ? numerics::float2{} : target.logical_size();
            const auto fill = fit ? 1.0f : 0.0f;
            require(sheet.synchronized_resize() == ahead && target.root().Size() == size && target.canvas().Size() == size &&
                target.root().RelativeSizeAdjustment() == numerics::float2{units, units} &&
                target.canvas().RelativeSizeAdjustment() == numerics::float2{fill, fill},
                "The content did not follow its frame in the selected resize mode");
            require(same(sheet.drawn(), after) && !sheet.paints.empty() &&
                std::ranges::all_of(sheet.paints, [&](SIZE size) { return same(size, after); }), "The content was painted at another size");
            // Windows can change the region of a borderless window. Maximizing or restoring
            // an extended frame also refreshes the title bar after the size takes effect.
            if (frame == Window::Frame::standard || (frame == Window::Frame::extended && maximized == IsZoomed(hwnd))) {
                require(sheet.paints.size() == 1, "The content was painted again");
            }
            require(same(sheet.client_pixels(), after), "The window kept a size that was only prepared");
        };
        const std::array changes{SIZE{60, 40}, SIZE{-90, 10}, SIZE{-10, -60}};
        auto& target = sheet.composition_target();
        require(target.root().Size() == target.logical_size(), "The initial root lost its size");
        SendMessageW(hwnd, WM_ENTERSIZEMOVE, 0, 0);
        for (const auto by : changes) { check([&] { change(hwnd, by); }, true, true); }
        target.resize({240, 180}, 144);
        require(target.root().Size() == numerics::float2{160, 120} && target.canvas().Size() == target.root().Size() &&
            target.root().RelativeSizeAdjustment() == numerics::float2{} && target.canvas().RelativeSizeAdjustment() == numerics::float2{},
            "An explicit surface size was stretched to the window");
        sheet.invalidate();
        sheet.settle();

        sheet.set_synchronized_resize(false);
        for (const auto by : changes) { check([&] { change(hwnd, by); }, false); }

        sheet.set_synchronized_resize(true);
        const auto overlay = app.compositor().CreateSpriteVisual();
        target.root().Children().InsertAtTop(overlay);
        check([&] { change(hwnd, {10, 20}); }, true);
        target.root().Children().Remove(overlay);
        for (const auto by : changes) { check([&] { change(hwnd, by); }, true, true); }
        SendMessageW(hwnd, WM_EXITSIZEMOVE, 0, 0);
        require(target.root().Size() == target.logical_size() && target.canvas().Size() == target.logical_size() &&
            target.root().RelativeSizeAdjustment() == numerics::float2{} && target.canvas().RelativeSizeAdjustment() == numerics::float2{},
            "The root kept its relative size after the drag");
        check([&] { sheet.show(SW_MAXIMIZE); }, true);
        check([&] { sheet.show(SW_RESTORE); }, true);
        // Windows sends a size again that has not changed. Its content can depend on more than that.
        sheet.forget();
        SendMessageW(hwnd, WM_SIZE, SIZE_RESTORED, 0);
        require(sheet.resizes.size() == 1, "A repeated size was taken for the prepared one");
        sheet.settle();

        const auto size = applied(hwnd);
        sheet.show(SW_SHOWMINNOACTIVE);
        sheet.settle();
        sheet.show(SW_SHOWNOACTIVATE);
        sheet.settle();
        require(same(sheet.client_pixels(), size) && same(sheet.drawn(), size), "Restoring a minimized window lost its content");

        sheet.show(SW_HIDE);
        sheet.forget();
        change(hwnd, {30, 30});
        require(sheet.resizes.size() == 1 && same(sheet.resizes.front().applied, sheet.resizes.front().told), "A hidden window was prepared");
        sheet.show(SW_SHOWNOACTIVATE);
        sheet.settle();
        require(same(sheet.drawn(), applied(hwnd)), "Showing the window left the content of an earlier size");

        RECT box{};
        THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(hwnd, &box));
        box.right += 40;
        sheet.forget();
        SendMessageW(hwnd, WM_DPICHANGED, MAKEWPARAM(sheet.dpi(), sheet.dpi()), reinterpret_cast<LPARAM>(&box));
        require(same(sheet.arrivals.at(0).drawn, applied(hwnd)), "The size for another monitor was not prepared");
        sheet.settle();
        require(same(sheet.drawn(), applied(hwnd)), "The size for another monitor lost its content");
        require(sheet.resizes.size() == 1, "A DPI change resized the window twice");
        // A borderless window can also repaint when Windows updates its region.
        if (frame != Window::Frame::resizable_borderless) {
            require(sheet.paints.size() == 1, "A DPI resize painted the same size twice");
        }
        sheet.forget();
        THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(hwnd, &box));
        SendMessageW(hwnd, WM_DPICHANGED, MAKEWPARAM(sheet.dpi(), sheet.dpi()), reinterpret_cast<LPARAM>(&box));
        sheet.settle();
        require(sheet.resizes.size() == 1 && !sheet.paints.empty(), "A DPI change without a resize lost its redraw");

        sheet.set_synchronized_resize(false);
        check([&] { change(hwnd, {-20, 20}); }, false);
    }

    // A painter may request its next animation frame while drawing this one.
    {
        Sheet sheet{app};
        sheet.show(SW_SHOWNOACTIVATE);
        sheet.settle();
        sheet.forget();
        sheet.painting = [&] { sheet.invalidate(); };
        change(sheet.hwnd(), {32, 18});
        sheet.rethrow_callback_error();
        const auto paints = sheet.paints.size();
        require(paints == 1 && sheet.resizes.size() == 1 && same(sheet.arrivals.at(0).drawn, applied(sheet.hwnd())),
            "A painter requesting its next frame stalled resize");
        sheet.painting = {};
        sheet.settle();
        require(sheet.paints.size() > paints, "The next animation frame was lost");
    }
    Window native{app, L"Native content", 240, 120};
    Sheet parent{app};
    Window child{app, L"Pane", 40, 20, Window::Content::composition, parent.hwnd()};
    parent.show(SW_SHOWNOACTIVATE);
    parent.settle();
    Sheet fixed{app, Window::Frame::borderless};
    Window raw{app, L"Custom rendering", 240, 120, nullptr, WS_EX_NOREDIRECTIONBITMAP};
    ElementWindow menu{app, L"Native menu", 240, 120, Window::Content::native, std::make_shared<Element>()};
    PopupWindow popup{parent, std::make_shared<Element>(), L"Suggestions",
        {.activation = PopupWindow::Activation::keep_owner_focus}};
    unsigned waits{};
    const Waiting waiting{[&] { ++waits; }};
    for (Window* window : std::array<Window*, 5>{&native, &child, &fixed, &raw, &menu}) {
        window->show(SW_SHOWNOACTIVATE);
        change(window->hwnd(), {20, 10});
        window->rethrow_callback_error();
    }
    popup.show_at({40, 40}, {180, 80});
    popup.show_at({40, 40}, {180, 120});
    popup.close();
    require(!waits, "A child, popup, fixed or native window waited for a frame by default");
    fixed.set_synchronized_resize(true);
    change(fixed.hwnd(), {20, 10});
    require(waits == 1, "A fixed composition window could not opt in");
    require(testing::rejects(E_INVALIDARG, [&] { native.set_synchronized_resize(true); }) &&
        testing::rejects(E_INVALIDARG, [&] { child.set_synchronized_resize(true); }), "A window without content of its own was accepted");
    THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(parent.hwnd()));
    require(testing::rejects(HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE), [&] { parent.set_synchronized_resize(true); }),
        "A closed window was accepted");
    return 0;
}

// What a handler may do while a size is prepared.
int handlers(const testing::Options& options) {
    Application app{options.warp};
    {
        Sheet sheet{app};
        const auto hwnd = sheet.hwnd();
        sheet.set_synchronized_resize(true);
        sheet.show(SW_SHOWNOACTIVATE);
        sheet.settle();

        // An update inside on_resize joins the one that prepares.
        sheet.resizing = [&] { app.update(sheet, [] {}); };
        sheet.forget();
        change(hwnd, {40, 20});
        require(same(sheet.arrivals.at(0).drawn, applied(hwnd)) && sheet.arrivals.front().committed && sheet.paints.size() == 1,
            "An update of the handler came between the content and the size");

        // It may insist on a size: another one than Windows is about to apply, or the one it has.
        const auto fixed = applied(hwnd);
        const auto insist = [&](SIZE size) {
            sheet.resizing = [&sheet, hwnd, size] {
                if (const auto now = sheet.client_pixels(); !same(now, size)) {
                    RECT box{0, 0, size.cx, size.cy};
                    THROW_IF_WIN32_BOOL_FALSE(AdjustWindowRectExForDpi(&box, static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE)), FALSE,
                        static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE)), sheet.dpi()));
                    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(hwnd, nullptr, 0, 0, box.right - box.left, box.bottom - box.top,
                        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
                }
            };
            change(hwnd, {30, 30});
            sheet.settle();
            require(same(applied(hwnd), size) && same(sheet.client_pixels(), size) && same(sheet.drawn(), size),
                "The size that a handler chose was lost");
        };
        insist(fixed);
        insist({fixed.cx + 11, fixed.cy + 7});

        // A change of the frame alone is no other size.
        sheet.resizing = [&] {
            THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED));
        };
        sheet.forget();
        change(hwnd, {25, 0});
        require(sheet.resizes.size() == 1 && same(sheet.arrivals.at(0).drawn, applied(hwnd)), "A new frame discarded the prepared size");

        // Turned off by the handler, the size arrives as it otherwise would.
        sheet.resizing = [&] { sheet.set_synchronized_resize(false); };
        change(hwnd, {-30, 0});
        sheet.settle();
        require(same(sheet.client_pixels(), applied(hwnd)) && same(sheet.drawn(), applied(hwnd)), "Turning it off lost the size");
        sheet.set_synchronized_resize(true);
        sheet.resizing = {};

        // A size that is set while something is painted cannot be prepared.
        sheet.painting = [&] {
            sheet.painting = {};
            change(hwnd, {15, 15});
        };
        sheet.invalidate();
        sheet.settle();
        require(same(sheet.drawn(), applied(hwnd)), "A size set while painting was lost");
    }
    {
        // The frame keeps its answer, and the size comes again.
        Sheet sheet{app};
        sheet.set_synchronized_resize(true);
        sheet.show(SW_SHOWNOACTIVATE);
        sheet.settle();
        sheet.resizing = [&] {
            sheet.resizing = {};
            throw std::runtime_error("resize");
        };
        sheet.forget();
        change(sheet.hwnd(), {40, 20});
        require(testing::throws<std::runtime_error>([&] { sheet.rethrow_callback_error(); }), "A failed handler was not reported");
        require(sheet.resizes.size() == 2 && same(sheet.resizes.back().told, applied(sheet.hwnd())) &&
            same(sheet.client_pixels(), applied(sheet.hwnd())), "The size was not announced again after a failure");
        // It has not waited, so in a group the next one does, once the failure has been reported.
        const auto report = [&] { return testing::throws<std::runtime_error>([&] { app.update(sheet, [] {}); }); };
        require(report(), "An update went on after a failure");
        sheet.resizing = [&] {
            sheet.resizing = {};
            throw std::runtime_error("resize");
        };
        unsigned waits{};
        const Waiting waiting{[&] { ++waits; }};
        sheet.group_resizes([&] {
            change(sheet.hwnd(), {10, 10});
            require(!waits && report(), "A size that failed waited, or was not reported");
            change(sheet.hwnd(), {10, 10});
            change(sheet.hwnd(), {10, 10});
        });
        require(waits == 1, "A group did not wait after a size that failed");
    }
    return 0;
}

int closing(const testing::Options& options) {
    Application app{options.warp};
    {
        Sheet sheet{app};
        sheet.set_synchronized_resize(true);
        sheet.show(SW_SHOWNOACTIVATE);
        sheet.settle();
        sheet.resizing = [&] { THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(sheet.hwnd())); };
        SetWindowPos(sheet.hwnd(), nullptr, 0, 0, 500, 400, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        require(!sheet.hwnd(), "The window did not close while its size was prepared");
        sheet.rethrow_callback_error();
    }
    {
        auto sheet = std::make_unique<Sheet>(app);
        const auto hwnd = sheet->hwnd();
        sheet->set_synchronized_resize(true);
        sheet->show(SW_SHOWNOACTIVATE);
        sheet->settle();
        sheet->arriving = [&] { app.retire(std::move(sheet)); };
        SetWindowPos(hwnd, nullptr, 0, 0, 500, 400, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        require(!sheet && !IsWindow(hwnd), "The window was not retired after its size arrived");
    }
    // A handler of the layout closes the window around it. With a hosted window the layout comes in on_resize,
    // and otherwise with the painting.
    for (const auto [synchronized, hosted] : {std::pair{true, true}, {true, false}, {false, true}, {false, false}}) {
        const auto root = std::make_shared<Reader>();
        Sheet sheet{app, Window::Frame::standard, root};
        NativeControl edit{sheet, L"EDIT", WS_TABSTOP | WS_VISIBLE | ES_AUTOHSCROLL};
        const auto field = std::make_shared<HostedWindow>(edit.hwnd());
        if (hosted) { root->add(field); }
        sheet.set_synchronized_resize(synchronized);
        sheet.show(SW_SHOWNOACTIVATE);
        sheet.settle();
        root->laidOut = [&] { THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(sheet.hwnd())); };
        SetWindowPos(sheet.hwnd(), nullptr, 0, 0, 500, 400, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        sheet.settle();
        require(!sheet.hwnd() && !field->hwnd(), "The layout did not close the window");
        sheet.rethrow_callback_error();
    }
    // It retires the pane that it belongs to.
    {
        Sheet sheet{app};
        const auto root = std::make_shared<Reader>();
        auto pane = std::make_unique<ElementWindow>(app, L"Pane", 100, 100, root, sheet.hwnd());
        const auto hwnd = pane->hwnd();
        sheet.set_synchronized_resize(true);
        sheet.show(SW_SHOWNOACTIVATE);
        sheet.settle();
        bool stayed{};
        sheet.resizing = [&] {
            root->laidOut = [&] {
                app.retire(std::move(pane));
                stayed = IsWindow(hwnd) != FALSE;
            };
            pane->set_bounds({0, 0, 140, 120});
        };
        change(sheet.hwnd(), {40, 40});
        require(stayed && !IsWindow(hwnd), "A pane was destroyed under its own layout");
        sheet.rethrow_callback_error();
    }
    app.close();
    return 0;
}

// An update keeps what it changes to itself until its end. Only a group shows each size on the way.
int updates(const testing::Options& options) {
    Application app{options.warp};
    const auto root = std::make_shared<Reader>();
    Sheet sheet{app, Window::Frame::standard, root}, other{app};
    for (auto* window : {&sheet, &other}) {
        window->set_synchronized_resize(true);
        window->show(SW_SHOWNOACTIVATE);
        window->settle();
        window->forget();
    }
    unsigned waits{};
    const Waiting waiting{[&] { ++waits; }};
    const auto uncommitted = [&] { return app.graphics().virtual_update_pending(); };
    app.update(sheet, [&] {
        app.graphics().mark_virtual_update();
        change(sheet.hwnd(), {100, 80});
        change(sheet.hwnd(), {-30, -50});
        change(other.hwnd(), {50, 50});
        require(uncommitted() && sheet.paints.empty() && other.paints.empty(), "A size submitted an update before its end");
    });
    require(!waits && !uncommitted(), "An update waited, or did not end with a commit");
    for (auto* window : {&sheet, &other}) {
        require(window->resizes.size() == window->arrivals.size() && std::ranges::all_of(window->resizes,
            [](const Sheet::Resize& resize) { return same(resize.told, resize.applied); }), "A size inside an update was prepared");
        require(same(window->resizes.back().told, applied(window->hwnd())) && same(window->drawn(), applied(window->hwnd())) &&
            same(window->paints.front(), applied(window->hwnd())), "An update did not end with the last size of each window");
        window->settle();
    }
    // One that changes while the size of another is prepared comes with it, in its handler or in the layout that
    // comes with the painting.
    for (const bool painting : {false, true}) {
        const auto act = [&] { change(other.hwnd(), {-20, -20}); };
        if (painting) { root->laidOut = act; }
        else { sheet.resizing = act; }
        other.forget();
        sheet.forget();
        waits = 0;
        change(sheet.hwnd(), {20, 20});
        require(waits == 1 && same(other.drawn(), applied(other.hwnd())) && other.paints.size() == 1 && !uncommitted() &&
            same(sheet.arrivals.at(0).drawn, applied(sheet.hwnd())), "Two windows that change together lost their content");
        sheet.resizing = {};
    }

    // The second window has its size already but shares the same automatic update.
    other.forget();
    other.painting = [&] { other.painting = {}; other.invalidate(); };
    sheet.resizing = [&] { change(other.hwnd(), {20, 20}); };
    sheet.painting = [&] { change(other.hwnd(), {5, 5}); };
    change(sheet.hwnd(), {20, 20});
    sheet.rethrow_callback_error();
    other.rethrow_callback_error();
    sheet.resizing = {};
    sheet.painting = {};
    other.painting = {};
    const auto paints = other.paints.size();
    require(paints == 1 && same(other.drawn(), applied(other.hwnd())), "The second window did not paint its size once");
    other.settle();
    require(other.paints.size() > paints, "The second window lost its next frame");

    // A later paint can replace the device the first window just drew on.
    sheet.forget();
    other.painting = [&] { other.painting = {}; app.graphics().recreate(); };
    sheet.resizing = [&] { change(other.hwnd(), {15, 10}); };
    change(sheet.hwnd(), {30, 10});
    sheet.rethrow_callback_error();
    other.rethrow_callback_error();
    sheet.resizing = {};
    require(sheet.paints.size() >= 2 && same(sheet.drawn(), applied(sheet.hwnd())),
        "A later device replacement left the first window stale");

    const auto grouped = [&](std::size_t sizes) {
        return waits == 1 && sheet.resizes.size() == sizes && std::ranges::equal(sheet.arrivals, sheet.resizes,
            [](const Sheet::Arrival& arrival, const Sheet::Resize& resize) { return arrival.committed && same(arrival.drawn, resize.told); });
    };
    sheet.forget();
    waits = 0;
    sheet.group_resizes([&] {
        change(sheet.hwnd(), {100, 80});
        sheet.group_resizes([&] { change(sheet.hwnd(), {-30, -50}); });
        change(sheet.hwnd(), {-10, -10});
    });
    require(grouped(3), "A group did not prepare each size, or waited for more than the first");
    // A group ends with its change, also when that fails.
    waits = 0;
    require(testing::throws<std::runtime_error>([&] { sheet.group_resizes([] { throw std::runtime_error("change"); }); }), "A failed change was hidden");
    for (int i = 0; i != 2; ++i) { change(sheet.hwnd(), {10, 10}); }
    require(waits == 2, "A group went on after its end");
    // Without synchronized sizes there is nothing to group.
    sheet.set_synchronized_resize(false);
    sheet.forget();
    waits = 0;
    sheet.group_resizes([&] { change(sheet.hwnd(), {-15, -15}); });
    require(!waits && same(sheet.resizes.at(0).applied, applied(sheet.hwnd())), "A group prepared a size of its own accord");
    sheet.group_resizes([&] { THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(sheet.hwnd())); });
    require(testing::rejects(HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE), [&] { sheet.group_resizes([] {}); }), "A closed window was grouped");
    other.rethrow_callback_error();
    return 0;
}

// Windows inside the window: composition panes come with the content, native ones once their parent has its size.
int children(const testing::Options& options) {
    class Pane final : public Window {
    public:
        Pane(Application& app, HWND parent) : Window(app, L"Pane", 40, 40, Content::composition, parent) {}
        CompositionWindowTarget target{*this, CompositionWindowTarget::Hosting::shared};
        std::function<void()> painting;

    private:
        void on_resize() override { invalidate(); }
        void on_paint() override {
            whole = paint_rect() && same({paint_rect()->right, paint_rect()->bottom}, client_pixels());
            target.render(*this, [](ScopedSurfaceDraw& draw, numerics::float2) { draw.context()->Clear(D2D1::ColorF(0x204060)); });
            if (painting) { painting(); }
        }

    public:
        bool whole{};
    };
    Application app{options.warp};
    auto root = std::make_shared<Element>(ElementLayout{.kind = ElementLayout::Kind::flex, .axis = layout::Axis::horizontal});
    Sheet sheet{app, Window::Frame::standard, root};
    Pane pane{app, sheet.hwnd()};
    NativeControl edit{sheet, L"EDIT", WS_TABSTOP | WS_VISIBLE | ES_AUTOHSCROLL};
    // The pane takes what the field leaves, so that both depend on the right edge.
    const auto fill = std::make_shared<HostedWindow>(pane), field = std::make_shared<HostedWindow>(edit.hwnd());
    fill->set_flex_grow(1);
    field->set_preferred_size({60, 30});
    root->add(fill);
    root->add(field);
    sheet.set_synchronized_resize(true);
    sheet.show(SW_SHOWNOACTIVATE);
    sheet.settle();
    const auto left = [&](HWND hwnd) {
        RECT box{};
        THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(hwnd, &box));
        MapWindowPoints(nullptr, sheet.hwnd(), reinterpret_cast<POINT*>(&box), 2);
        return box.left;
    };
    for (const LONG by : {70, -40}) {
        const auto width = applied(pane.hwnd()).cx, before = left(edit.hwnd());
        LONG place{}, painted{};
        sheet.arriving = [&] {
            place = left(edit.hwnd());
            painted = std::lround(pane.target.logical_size().x * pane.scale());
        };
        change(sheet.hwnd(), {by, 0});
        require(applied(pane.hwnd()).cx == width + by && painted == width + by && pane.whole, "A pane was not painted with the content around it");
        require(pane.target.root().Size() == pane.target.logical_size() && pane.target.canvas().RelativeSizeAdjustment() == numerics::float2{},
            "A child canvas was fitted to the top-level frame");
        require(place == before, "A native control moved before the window had its size");
        sheet.settle();
        require(left(edit.hwnd()) == before + by, "A native control did not follow");
    }
    sheet.arriving = {};
    sheet.forget();
    // Two painters asking for each other's next frame must not keep Windows from resizing.
    sheet.painting = [&] { pane.invalidate(); };
    pane.painting = [&] { sheet.invalidate(); };
    change(sheet.hwnd(), {20, 10});
    sheet.rethrow_callback_error();
    pane.rethrow_callback_error();
    sheet.painting = {};
    pane.painting = {};
    require(sheet.paints.size() == 1 && sheet.resizes.size() == 1, "A pane kept its parent painting during resize");
    sheet.settle();
    require(sheet.paints.size() > 1, "A pane's request to repaint its parent was lost");

    Pane sibling{app, sheet.hwnd()};
    Sheet driver{app};
    driver.show(SW_SHOWNOACTIVATE);
    driver.settle();
    // Whichever pane Windows visits last changes the size of the first.
    Pane* first{};
    auto paint = [&](Pane& current) {
        if (!first) { first = &current; }
        else if (first != &current) { change(first->hwnd(), {7, 5}); }
    };
    pane.painting = [&] { paint(pane); };
    sibling.painting = [&] { paint(sibling); };
    pane.invalidate();
    sibling.invalidate();
    // The sheet first joins in a later batch, when another window paints.
    driver.painting = [&] { change(sheet.hwnd(), {10, 10}); };
    change(driver.hwnd(), {20, 20});
    driver.painting = {};
    driver.rethrow_callback_error();
    sheet.rethrow_callback_error();
    pane.painting = {};
    sibling.painting = {};
    require(first && std::lround(first->target.logical_size().x * first->scale()) == applied(first->hwnd()).cx,
        "A pane resized by a later painter kept its old surface");
    return 0;
}

// A window with a target of its own, whose painter relies on paint_rect().
int plain(const testing::Options& options) {
    class Plain final : public Window {
    public:
        explicit Plain(Application& app) : Window(app, L"Plain", 320, 200, Content::composition) {}
        CompositionWindowTarget target{*this, CompositionWindowTarget::Hosting::standalone};
        SIZE arrived{}, asked{};
        [[nodiscard]] SIZE drawn() const {
            const auto size = target.logical_size();
            return {std::lround(size.x * scale()), std::lround(size.y * scale())};
        }

    private:
        void on_resize() override { invalidate(); }
        void on_paint() override {
            if (!paint_rect()) { return; }
            asked = {paint_rect()->right, paint_rect()->bottom};
            target.render(*this, [](ScopedSurfaceDraw& draw, numerics::float2) { draw.context()->Clear(D2D1::ColorF(0x204060)); });
        }
        std::optional<LRESULT> on_message(UINT message, WPARAM, LPARAM) override {
            if (message == WM_SIZE) { arrived = drawn(); }
            return std::nullopt;
        }
    };
    Application app{options.warp};
    Plain window{app};
    window.show(SW_SHOWNOACTIVATE);
    UpdateWindow(window.hwnd());
    for (const auto by : {SIZE{60, 40}, SIZE{-90, -10}}) {
        change(window.hwnd(), by);
        require(same(window.arrived, applied(window.hwnd())) && same(window.asked, window.arrived), "A plain window was not painted whole before its size");
    }
    // Windows has no client area to paint while the window is minimized.
    const auto size = applied(window.hwnd());
    window.show(SW_SHOWMINNOACTIVE);
    window.show(SW_SHOWMAXIMIZED);
    require(same(window.arrived, applied(window.hwnd())) && !same(window.arrived, size), "A minimized window came back without its content");
    window.rethrow_callback_error();
    return 0;
}

// The shape of a maximized window depends on its new frame.
int shape(const testing::Options& options) {
    Application app{options.warp};
    Sheet sheet{app, Window::Frame::resizable_borderless};
    const auto hwnd = sheet.hwnd();
    sheet.set_synchronized_resize(true);
    sheet.show(SW_SHOWNOACTIVATE);
    sheet.settle();
    const auto fits = [&](LONG width) {
        RECT box{}, region{};
        POINT origin{};
        THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(hwnd, &box));
        THROW_IF_WIN32_BOOL_FALSE(ClientToScreen(hwnd, &origin));
        return GetWindowRgnBox(hwnd, &region) == SIMPLEREGION && region.left == origin.x - box.left && region.top == origin.y - box.top &&
            region.right - region.left == MulDiv(width, sheet.dpi(), 96);
    };
    for (const auto [command, width] : {std::pair{SW_MAXIMIZE, 150}, {SW_RESTORE, 90}}) {
        bool early{};
        sheet.resizing = [&, width] { sheet.set_shape(std::array{layout::Rect{0, 0, static_cast<float>(width), 60}}); };
        sheet.arriving = [&, width] {
            RECT region{};
            early = GetWindowRgnBox(hwnd, &region) != ERROR && region.right - region.left == MulDiv(width, sheet.dpi(), 96);
        };
        sheet.show(command);
        sheet.settle();
        require(!early, "A shape came before the frame it belongs to");
        require(fits(width) && same(sheet.drawn(), applied(hwnd)), "A shape set with the size does not fit the new frame");
    }
    sheet.arriving = {};
    sheet.resizing = [&] { sheet.set_shape({}); };
    change(hwnd, {40, 40});
    sheet.settle();
    RECT region{};
    // Windows may give the window a region of its own.
    require(GetWindowRgnBox(hwnd, &region) == ERROR || region.right >= applied(hwnd).cx, "A shape that was cleared with the size stayed");
    return 0;
}
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {{"content", content}, {"handlers", handlers}, {"closing", closing}, {"updates", updates},
        {"children", children}, {"plain", plain}, {"shape", shape}});
}
