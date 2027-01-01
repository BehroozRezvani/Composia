#include <composia/Button.hpp>
#include <composia/ElementWindow.hpp>
#include <composia/HostedVisual.hpp>
#include <composia/HostedWindow.hpp>
#include <composia/NativeControl.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <composia/TextBox.hpp>
#include "support/TestSupport.hpp"
#include <chrono>
#include <cmath>
#include <commctrl.h>
#include <imm.h>
#include <UIAutomationCore.h>
#include <optional>
#include <stdexcept>
#include <utility>

using namespace composia;
using testing::require;
using Kind = ElementLayout::Kind;

namespace {
class Tile : public Element {
public:
    explicit Tile(UINT32 color) : color(color) {}
    UINT32 color;
    std::function<bool(const ContextMenuEvent&)> menu;
    unsigned paints{};
    bool repaint{}, fail{};
    layout::Point lastPress{};
    unsigned lastKey{}, captureLosses{};
    using Element::capture_pointer;
    void on_capture_lost() noexcept override { ++captureLosses; }

private:
    void paint(ScopedSurfaceDraw& draw) override {
        ++paints;
        if (std::exchange(repaint, false)) { invalidate(); }
        if (std::exchange(fail, false)) { throw std::runtime_error("Tile paint failed"); }
        // Deliberately overdraw all edges. The host installs the local transform and clip.
        draw.context()->FillRectangle({-100, -100, bounds().width + 100, bounds().height + 100}, draw.solid_brush(color));
    }
    bool on_pointer(const PointerEvent& e) override {
        if (e.kind == PointerEvent::Kind::down || e.kind == PointerEvent::Kind::wheel) {
            require(e.timeMs == static_cast<std::uint32_t>(GetMessageTime()), "Pointer lost its message time");
        }
        if (e.kind != PointerEvent::Kind::down) { return false; }
        lastPress = e.position;
        return true;
    }
    bool on_key(const KeyEvent& e) override {
        if (e.key == VK_TAB) { return false; }
        lastKey = e.key;
        return true;
    }
    bool on_context_menu(const ContextMenuEvent& e) override { return menu && menu(e); }
};

// Draws a surface of its own from its layout hook, as an element showing a picture in the
// compositor does when its size changes.
class SelfDrawn final : public Element {
public:
    explicit SelfDrawn(Application& app) : app_(app) { observe_layout(); }
    composition::CompositionDrawingSurface surface{nullptr};
    unsigned draws{};
    bool failLayout{};

private:
    void on_layout_updated() override {
        if (failLayout) { throw std::runtime_error("layout failed"); }
        if (!surface) {
            surface = app_.graphics().composition_device().CreateDrawingSurface({8, 8},
                winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                winrt::Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
        }
        app_.render([&] {
            ScopedSurfaceDraw draw{surface, app_.graphics(), 96};
            draw.context()->Clear(D2D1::ColorF(0x30A050));
            draw.finish();
        });
        ++draws;
    }
    Application& app_;
};

void flush(ElementWindow& window) {
    MSG msg{};
    while (PeekMessageW(&msg, window.hwnd(), 0xC000, 0xFFFF, PM_REMOVE)) {
        DispatchMessageW(&msg);
    }
    UpdateWindow(window.hwnd());
    window.rethrow_callback_error();
}

int lifetime(const testing::Options& options) {
    Application app{options.warp};
    for (int i = 0; i < 12; ++i) {
        const bool commitWhileOpen = i % 3 == 2;
        HWND handle{};
        std::weak_ptr<Tile> weak;
        {
            auto root = std::make_shared<Tile>(0x408020);
            weak = root;
            ElementWindow window{app, L"Transient", 140, 80, root};
            handle = window.hwnd();
            window.show(SW_SHOWNOACTIVATE);
            flush(window);
            require(root->paints, "The short-lived window never painted");
            if (commitWhileOpen) { app.commit(); }
        }
        require(weak.expired() && !IsWindow(handle), "Window teardown retained its tree or HWND");
        app.commit();
    }
    auto closing = std::make_unique<ElementWindow>(app, L"Close while expanding", 140, 80,
        std::make_shared<Tile>(0x408020));
    closing->show(SW_SHOWNOACTIVATE);
    flush(*closing);
    const auto handle = closing->hwnd();
    closing->set_damage_expander([&](layout::Rect r) {
        closing.reset();
        return r;
    });
    closing->invalidate({2, 2, 4, 4});
    UpdateWindow(handle);
    require(!closing && !IsWindow(handle), "Expanding damage retained a closed window");
    app.close();
    return 0;
}

int pixels(const testing::Options& options) {
    Application app{options.warp};
    {
        using namespace winrt::Windows::Graphics::DirectX;
        auto tile = std::make_shared<Tile>(0x00FF00);
        ElementTree tree(tile);
        tree.set_viewport({80, 80});
        tree.update_layout();
        auto surface = app.graphics().composition_device().CreateDrawingSurface({100, 100},
            DirectXPixelFormat::B8G8R8A8UIntNormalized, DirectXAlphaMode::Premultiplied);
        const auto paint = [&](int start) {
            ScopedSurfaceDraw draw(surface, app.graphics(), 120, RECT{start, start, 100, 100});
            tree.paint(draw);
            draw.finish();
        };
        const auto covered = [&](int x, int y) { return testing::surface_pixel(app, surface, x, y).a != 0; };

        // At 125%, 42..50 DIPs puts both edges on pixel centers. Moving the update
        // in the atlas must not change which pixels belong to the tile.
        tile->set_clip(layout::Rect{42, 42, 8, 8});
        for (int i = 0; i < 12; ++i) {
            paint(i);
            require(covered(52, 52) && covered(61, 61) && !covered(51, 56) && !covered(56, 51) &&
                    !covered(62, 56) && !covered(56, 62), "A fractional element clip shifted across repaints");
        }
        // Recomputing the width from a different left edge must preserve the tie at 15.5 pixels.
        tile->set_clip(layout::Rect{2.3f, 2.3f, 10.1f, 10.1f});
        for (int i : {0, 3}) {
            paint(i);
            require(covered(14, 14) && !covered(15, 8) && !covered(8, 15), "A partial repaint moved the far edges");
        }
    }
    {
        auto root = std::make_shared<Element>(ElementLayout{Kind::stack, layout::Axis::horizontal, 4});
        auto panel = std::make_shared<Element>();
        panel->set_preferred_size({40, 20});
        auto back = std::make_shared<Tile>(0xAA0000);
        auto front = std::make_shared<Tile>(0x0000FF);
        auto side = std::make_shared<Tile>(0x00AA00);
        side->set_preferred_size({30, 10});
        front->set_offset({5, 5});
        panel->add(back);
        panel->add(front);
        root->add(panel);
        root->add(side);
        struct PaintWindow : ElementWindow {
            using ElementWindow::ElementWindow;
            using ElementWindow::on_paint;
        } window{app, L"Retained painting", 200, 100, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        const auto pixel = [&](int x, int y) {
            return testing::surface_pixel(app, window.composition_target().surface(),
                static_cast<LONG>(x * window.scale()), static_cast<LONG>(y * window.scale()));
        };
        require(testing::matches(pixel(2, 2), back->color) && testing::matches(pixel(10, 10), front->color) &&
            pixel(42, 10).a == 0 && testing::matches(pixel(50, 10), side->color), "Local transforms, stacking or ancestor clip");
        // The same places on the screen, for a popup or a drag.
        const auto on_screen = [&](float left, float top, float right, float bottom) {
            const auto px = [&](float dips) { return static_cast<LONG>(std::lround(dips * window.scale())); };
            RECT box{px(left), px(top), px(right), px(bottom)};
            MapWindowPoints(window.hwnd(), nullptr, reinterpret_cast<POINT*>(&box), 2);
            return box;
        };
        const auto whole = window.screen_bounds(*front), seen = window.screen_bounds(*front, true);
        const auto expected = on_screen(5, 5, 45, 105), clipped = on_screen(5, 5, 40, 100);
        require(EqualRect(&whole, &expected) && EqualRect(&seen, &clipped), "An element was not where the screen shows it");
        const auto elsewhere = std::make_shared<Tile>(0x203040);
        ElementTree otherTree{elsewhere};
        otherTree.set_viewport({50, 50});
        otherTree.update_layout();
        const auto stranger = window.screen_bounds(*elsewhere);
        require(elsewhere->bounds().width == 50 && IsRectEmpty(&stranger), "An element outside the window had a place on the screen");

        const auto before = side->paints;
        front->color = 0xEEC000;
        front->invalidate({2, 2, 10, 10});
        flush(window);
        const auto changed = pixel(10, 10), preserved = pixel(24, 10);
        std::cout << "partial RGB " << changed.r << ',' << changed.g << ',' << changed.b
            << " preserved RGB " << preserved.r << ',' << preserved.g << ',' << preserved.b
            << " sibling paints " << before << " -> " << side->paints << '\n';
        require(testing::matches(changed, front->color), "Dirty pixels kept their old color");
        require(testing::matches(preserved, 0x0000FF), "Partial repaint changed preserved pixels");
        require(side->paints == before, "Partial repaint visited a clean sibling");
        // A change under one element can also affect a neighbouring surface effect.
        unsigned expanded{};
        window.set_damage_expander([&](layout::Rect dirty) {
            require(dirty.contains(10, 10) && !dirty.contains(50, 10), "Damage was not in viewport DIPs");
            ++expanded;
            window.set_damage_expander({});
            return layout::Rect{48, -10, 6, 24};
        });
        side->color = 0xCE7070;
        front->color = 0xD50088;
        front->invalidate({2, 2, 10, 10});
        flush(window);
        require(expanded == 1 && testing::matches(pixel(10, 10), front->color) &&
            testing::matches(pixel(50, 10), side->color) && testing::matches(pixel(60, 10), 0x00AA00),
            "Expanded damage dropped the original area or painted outside the union");
        const auto siblings = side->paints;
        window.invalidate({6, 6, 5, 5});
        flush(window);
        require(side->paints == siblings && expanded == 1, "Removed damage expander still ran");
        const auto count = front->paints;
        app.update(window, [&] { front->invalidate(); });
        flush(window);
        require(front->paints == count + 1, "An update painted the same damage twice");
        front->repaint = true;
        app.update(window, [&] { front->invalidate(); });
        flush(window);
        require(front->paints == count + 3, "A repaint requested during drawing was lost");
        side->color = 0x66AA66;
        side->invalidate();
        (void)window.snapshot({0, 0, 100, 40});
        window.invalidate({5, 5, 10, 10});
        UpdateWindow(window.hwnd());
        flush(window);
        require(testing::matches(pixel(50, 5), side->color), "A snapshot or partial paint lost pending damage");
        front->fail = true;
        front->color = 0xDD8800;
        bool failed{};
        front->invalidate();
        try { window.on_paint(); }
        catch (const std::runtime_error&) { failed = true; }
        flush(window);
        require(failed && testing::matches(pixel(10, 10), front->color), "A failed paint lost pending damage");
        back->set_z_index(1);
        flush(window);
        require(testing::matches(pixel(24, 10), back->color), "Z-order invalidation failed to restore the front layer");
        panel->set_offset({0, 12});
        flush(window);
        require(pixel(20, 6).a == 0 && testing::matches(pixel(20, 16), back->color), "Moving a panel left stale pixels");

        window.elements().set_background(0x294561);
        flush(window);
        require(testing::matches(pixel(20, 6), 0x294561) && pixel(20, 6).a == 255, "Window background was not opaque");
        auto snapshot = window.snapshot({0, 0, 40, 20}).Brush().as<composition::CompositionSurfaceBrush>();
        const auto image = snapshot.Surface().as<composition::CompositionDrawingSurface>();
        require(testing::surface_pixel(app, image, static_cast<LONG>(20 * window.scale()), static_cast<LONG>(6 * window.scale())).a == 0,
            "An isolated snapshot inherited the window background");
        window.elements().set_background(std::nullopt);
        flush(window);
        require(pixel(20, 6).a == 0, "Removing the window background left an opaque patch");

        const auto client = window.client_bounds();
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(window.hwnd(), nullptr, 0, 0, 320, 220, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
        flush(window);
        require(root->bounds().width != client.width && root->bounds().width == window.client_bounds().width &&
            root->bounds().height == window.client_bounds().height, "WM_SIZE did not arrange the root");
        app.graphics().recreate();
        window.invalidate({2, 2, 4, 4});
        flush(window);
        require(testing::matches(pixel(50, 20), side->color), "Device replacement lost content outside partial invalidation");
    }
    app.close();
    return 0;
}

int navigation(const testing::Options& options) {
    testing::reset_keyboard();
    Application app{options.warp};
    {
        Window parent{app, L"Focus traversal", 360, 140};
        auto scroll = std::make_shared<Element>(ElementLayout{Kind::scroll});
        auto list = std::make_shared<Element>(ElementLayout{Kind::stack});
        for (int i = 0; i < 64; ++i) {
            auto row = std::make_shared<Tile>(0x203040);
            row->set_preferred_size({100, 20});
            row->set_focusable(true);
            list->add(row);
        }
        scroll->add(list);
        ElementWindow pane{app, L"Choices", 100, 60, scroll, parent.hwnd()};
        NativeControl edit{parent, L"EDIT", WS_TABSTOP | WS_VISIBLE};
        edit.set_bounds({140, 0, 160, 40});
        parent.show(SW_SHOWNOACTIVATE);
        flush(pane);
        auto& tree = pane.elements();
        const auto first = std::static_pointer_cast<Tile>(list->children().front());
        const auto last = std::static_pointer_cast<Tile>(list->children().back());
        const auto initialPaints = first->paints;
        tree.focus(last.get());
        flush(pane);
        require(initialPaints && last->paints && first->paints == initialPaints, "Scrolling repainted an offscreen row");
        POINT cursor{4, static_cast<LONG>(50 * pane.scale())};
        ClientToScreen(pane.hwnd(), &cursor);
        SendMessageW(pane.hwnd(), WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), MAKELPARAM(cursor.x, cursor.y));
        flush(pane);
        const auto selected = std::static_pointer_cast<Tile>(list->children()[59]);
        edit.focus();
        SendMessageW(pane.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(static_cast<int>(4 * pane.scale()),
            static_cast<int>(20 * pane.scale())));
        require(pane.focused() && selected->focused() && selected->lastPress.x > 0 && selected->lastPress.y < 20,
            "Pointer focus entry lost the scrolled hit or local coordinates");
        SendMessageW(pane.hwnd(), WM_KEYDOWN, 'A', 0);
        require(selected->lastKey == 'A', "Window did not route the key to the logical focus");
        const auto tab = [&] {
            MSG message{};
            message.hwnd = pane.hwnd();
            message.message = WM_KEYDOWN;
            message.wParam = VK_TAB;
            if (!IsDialogMessageW(parent.hwnd(), &message)) { DispatchMessageW(&message); }
            pane.rethrow_callback_error();
        };
        tab();
        require(tree.focused() == list->children()[60].get(), "Tab escaped before the last drawn tab stop");
        tree.focus(last.get());
        tab();
        require(GetFocus() == edit.hwnd() && !tree.focused(), "Tab did not leave the last element for the native control");

        require(pane.focus_element(*last) && last->capture_pointer() && GetCapture() == pane.hwnd(),
                "Could not capture the pointer on the focused row");
        parent.set_enabled(false);
        require(!pane.enabled() && !tree.focused() && last->captureLosses == 1 && GetCapture() != pane.hwnd(),
                "Disabling the parent left its pane focused or captured");
        parent.set_enabled(true);
        require(pane.focus_element(*last) && last->captureLosses == 1, "The pane did not regain focus cleanly");

        pane.set_enabled(false);
        parent.capture_pointer();
        require(!last->capture_pointer() && GetCapture() == parent.hwnd(), "A disabled host took native capture");
        parent.release_pointer();
        pane.set_enabled(true);

        // SetCapture notifies the old window before it returns to the new one.
        parent.capture_pointer();
        auto lost = parent.on_pointer_capture_lost([&] { last->set_enabled(false); });
        require(!last->capture_pointer() && !last->enabled() && last->captureLosses == 1 &&
                !pane.pointer_captured() && GetCapture() != pane.hwnd(),
                "A native capture callback disabled the row but left the pointer captured");
    }
    app.close();
    return 0;
}

int hosted(const testing::Options& options) {
    testing::reset_keyboard();
    Application app{options.warp};
    {
        auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto before = std::make_shared<Tile>(0x203040);
        before->set_preferred_size({100, 20});
        before->set_focusable(true);
        auto scroll = std::make_shared<Element>(ElementLayout{Kind::scroll, layout::Axis::vertical, 0, 1, 100.f});
        auto content = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto spacer = std::make_shared<Element>();
        spacer->set_preferred_size({100, 30});
        auto tail = std::make_shared<Element>();
        tail->set_preferred_size({100, 200});
        auto after = std::make_shared<Tile>(0x406080);
        after->set_preferred_size({100, 20});
        after->set_focusable(true);
        content->add(spacer);
        scroll->add(content);
        root->add(before);
        root->add(scroll);
        root->add(after);
        ElementWindow window{app, L"Hosted windows", 200, 160, root};
        NativeControl edit{window, L"EDIT", WS_TABSTOP | WS_VISIBLE | ES_AUTOHSCROLL};
        auto host = std::make_shared<HostedWindow>(edit.hwnd());
        require(testing::throws<std::invalid_argument>([&] { (void)HostedWindow(edit.hwnd()); }),
            "Duplicate HostedWindow on the same HWND was accepted");
        const auto shown = [&] { return (GetWindowLongPtrW(edit.hwnd(), GWL_STYLE) & WS_VISIBLE) != 0; };
        require(!shown(), "A detached hosted window was left visible");
        host->set_preferred_size({120, 40});
        content->add(host);
        content->add(tail);
        window.show(SW_SHOWNOACTIVATE);
        flush(window);

        // The scroll viewport spans 20 to 120 DIPs; the hosted element starts 30 DIPs into it.
        const auto scale = window.scale();
        const auto px = [&](float dips) { return static_cast<LONG>(std::lround(dips * scale)); };
        const auto placed = [&] {
            RECT r{};
            GetWindowRect(edit.hwnd(), &r);
            MapWindowPoints(nullptr, window.hwnd(), reinterpret_cast<POINT*>(&r), 2);
            return r;
        };
        const auto visible_part = [&] {
            RECT r{};
            return GetWindowRgnBox(edit.hwnd(), &r) == ERROR ? std::optional<RECT>{} : std::optional<RECT>{r};
        };
        auto r = placed();
        require(shown() && r.left == 0 && r.top == px(50) && r.right == window.client_pixels().cx &&
            r.bottom == px(90) && !visible_part(), "Hosted window placement");

        // Moving or resizing the child HWND externally must be corrected on the next layout.
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(edit.hwnd(), nullptr, 30, 120, 40, 20, SWP_NOZORDER | SWP_NOACTIVATE));
        require(placed().left == 30 && placed().top == 120, "External SetWindowPos did not move the child HWND");
        host->invalidate_measure();
        flush(window);
        r = placed();
        require(shown() && r.left == 0 && r.top == px(50) && r.right == window.client_pixels().cx &&
            r.bottom == px(90), "Next layout did not move an externally moved HostedWindow back");

        // Self-sizing controls (COMBOBOX) choose their own height; idle repaints must not
        // re-place them or close an open dropdown, and mirrored hosts must not re-place idly.
        {
            struct PosCounter {
                int count{};
                static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) noexcept {
                    if (msg == WM_WINDOWPOSCHANGING) { ++reinterpret_cast<PosCounter*>(data)->count; }
                    return DefSubclassProc(hwnd, msg, w, l);
                }
            };
            auto comboRoot = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
            ElementWindow comboWin{app, L"ComboHost", 260, 180, comboRoot};
            NativeControl combo{comboWin, L"COMBOBOX", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP};
            SendMessageW(combo.hwnd(), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"One"));
            SendMessageW(combo.hwnd(), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Two"));
            SendMessageW(combo.hwnd(), CB_SETCURSEL, 0, 0);
            auto hostedCombo = std::make_shared<HostedWindow>(combo.hwnd());
            hostedCombo->set_preferred_size({160, 48});
            comboRoot->add(hostedCombo);
            comboWin.show(SW_SHOWNOACTIVATE);
            flush(comboWin);
            PosCounter comboMoves;
            THROW_IF_WIN32_BOOL_FALSE(SetWindowSubclass(combo.hwnd(), PosCounter::proc, 77, reinterpret_cast<DWORD_PTR>(&comboMoves)));
            const auto unsubCombo = wil::scope_exit([&] { RemoveWindowSubclass(combo.hwnd(), PosCounter::proc, 77); });
            SendMessageW(combo.hwnd(), CB_SHOWDROPDOWN, TRUE, 0);
            require(SendMessageW(combo.hwnd(), CB_GETDROPPEDSTATE, 0, 0) != FALSE, "Combo dropdown did not open");
            comboMoves.count = 0;
            comboRoot->invalidate();
            flush(comboWin);
            comboRoot->invalidate();
            flush(comboWin);
            require(comboMoves.count == 0 && SendMessageW(combo.hwnd(), CB_GETDROPPEDSTATE, 0, 0) != FALSE,
                "Idle repaints re-placed a self-sizing COMBOBOX or closed its open dropdown");
            SendMessageW(combo.hwnd(), CB_SHOWDROPDOWN, FALSE, 0);

            auto rtlRoot = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
            Window::Options rtlOpts{};
            rtlOpts.extendedStyle = WS_EX_LAYOUTRTL;
            ElementWindow rtlWin{app, L"MirroredHost", 260, 120, rtlRoot, rtlOpts};
            NativeControl rtlEdit{rtlWin, L"EDIT", WS_TABSTOP};
            auto hostedRtl = std::make_shared<HostedWindow>(rtlEdit.hwnd());
            hostedRtl->set_preferred_size({120, 32});
            rtlRoot->add(hostedRtl);
            rtlWin.show(SW_SHOWNOACTIVATE);
            flush(rtlWin);
            PosCounter rtlMoves;
            THROW_IF_WIN32_BOOL_FALSE(SetWindowSubclass(rtlEdit.hwnd(), PosCounter::proc, 78, reinterpret_cast<DWORD_PTR>(&rtlMoves)));
            const auto unsubRtl = wil::scope_exit([&] { RemoveWindowSubclass(rtlEdit.hwnd(), PosCounter::proc, 78); });
            rtlRoot->invalidate();
            flush(rtlWin);
            rtlRoot->invalidate();
            flush(rtlWin);
            require(rtlMoves.count == 0, "Idle updates repeatedly re-placed a HostedWindow in a mirrored host");
        }

        scroll->set_scroll_offset(40);
        flush(window);
        r = placed();
        const auto part = visible_part();
        require(r.top == px(10) && r.bottom == px(50) && part && part->left == 0 && part->top == px(20) - px(10) &&
            part->bottom == px(50) - px(10), "Scrolling did not move the hosted window or clip it to the viewport");
        scroll->set_scroll_offset(80);
        flush(window);
        require(!shown(), "A scrolled-out hosted window was left visible");
        scroll->set_scroll_offset(0);
        flush(window);
        require(shown() && placed().top == px(50) && !visible_part(), "Revealing a hosted window kept its old place or region");

        const auto width = host->bounds().width;
        for (const auto clip : {layout::Rect{8, 0, width - 8, 40}, layout::Rect{0, 0, 96, 40}, layout::Rect{0, 0, width, 32}}) {
            host->set_clip(clip);
            flush(window);
            const auto clipped = visible_part();
            require(clipped && clipped->left == px(clip.x) && !clipped->top && clipped->right == px(clip.x + clip.width) &&
                    clipped->bottom == px(50 + clip.height) - px(50), "The hosted child ignored its partial clip");
        }
        host->set_clip(std::nullopt);
        flush(window);
        require(!visible_part() && window.focus_element(*host) && GetFocus() == edit.hwnd(), "Focus the unclipped child");

        scroll->set_enabled(false);
        flush(window);
        require(!IsWindowEnabled(edit.hwnd()) && GetFocus() != edit.hwnd(), "The disabled child kept focus or input");
        scroll->set_enabled(true);
        flush(window);
        require(IsWindowEnabled(edit.hwnd()), "Enabling the ancestor left the hosted window disabled");

        // Tab as Application::run delivers it: keys aimed at the root that it wants go straight to it.
        const auto tab = [&](HWND from, bool backwards = false) {
            BYTE keys[256]{};
            GetKeyboardState(keys);
            const auto shift = keys[VK_SHIFT], key = keys[VK_TAB];
            keys[VK_SHIFT] = backwards ? 0x80 : 0;
            keys[VK_TAB] = 0x80;
            SetKeyboardState(keys);
            MSG message{};
            message.hwnd = from;
            message.message = WM_KEYDOWN;
            message.wParam = VK_TAB;
            const bool wanted = from == window.hwnd() &&
                (SendMessageW(from, WM_GETDLGCODE, VK_TAB, reinterpret_cast<LPARAM>(&message)) & DLGC_WANTTAB);
            if (wanted || !IsDialogMessageW(window.hwnd(), &message)) { DispatchMessageW(&message); }
            keys[VK_SHIFT] = shift;
            keys[VK_TAB] = key;
            SetKeyboardState(keys);
            flush(window);
        };
        require(window.focus_element(*before), "Focus before the hosted window");
        tab(window.hwnd());
        require(GetFocus() == edit.hwnd(), "Tab did not enter the hosted window");
        tab(edit.hwnd());
        require(window.focused() && after->focused(), "Tab from the hosted window skipped the next element");
        tab(window.hwnd(), true);
        require(GetFocus() == edit.hwnd(), "Shift+Tab did not return to the hosted window");
        tab(edit.hwnd(), true);
        require(window.focused() && before->focused(), "Shift+Tab from the hosted window skipped the previous element");
        require(window.focus_element(*host) && GetFocus() == edit.hwnd(), "focus_element did not focus the hosted window");

        // A native field that can no longer have the focus leaves it to nobody, and Tab goes on from there.
        // A press can have given it the focus directly, from an element after it.
        // In the background it would have the focus again when the window is activated.
        Window other{app, L"Another window", 120, 80};
        other.show(SW_SHOWNOACTIVATE);
        for (const auto lose : {0, 1, 2, 3}) {
            for (const auto [pressed, background] : {std::pair{false, false}, {true, false}, {false, true}, {true, true}}) {
                require(window.focus_element(pressed ? static_cast<Element&>(*after) : *host), "Focus before the loss");
                if (pressed) { SetFocus(edit.hwnd()); }
                require(GetFocus() == edit.hwnd(), "The hosted window did not get the focus");
                if (background) { other.focus(); }
                const auto index = std::ranges::find(content->children(), host) - content->children().begin();
                if (lose == 0) { host->set_enabled(false); }
                if (lose == 1) { host->set_collapsed(true); }
                if (lose == 2) { content->remove(*host); }
                if (lose == 3) { scroll->set_scroll_offset(80); }
                flush(window);
                if (background) { SetActiveWindow(window.hwnd()); }
                require(window.focused() && !window.elements().focused(), "Another element replaced a hosted window that was lost");
                require(lose != 3 || (scroll->scroll_offset() == 80 && !shown()), "A focused hosted window scrolled back");
                tab(window.hwnd());
                require(after->focused(), "Tab did not go on from a hosted window that was lost");
                host->set_enabled(true);
                host->set_collapsed(false);
                if (lose == 2) { content->insert(static_cast<std::size_t>(index), host); }
                scroll->set_scroll_offset(0);
                flush(window);
            }
        }
        {
            // Tab and a press move the focus between two hosted windows, and the window around them hears of neither.
            NativeControl second{window, L"EDIT", WS_TABSTOP | WS_VISIBLE | ES_AUTOHSCROLL};
            const auto next = std::make_shared<HostedWindow>(second.hwnd());
            next->set_preferred_size({120, 40});
            content->insert(static_cast<std::size_t>(std::ranges::find(content->children(), host) - content->children().begin() + 1), next);
            flush(window);
            require(window.focus_element(*host), "Focus the first of two hosted windows");
            tab(edit.hwnd());
            require(GetFocus() == second.hwnd(), "Tab did not reach the second hosted window");
            SetFocus(edit.hwnd());
            host->set_enabled(false);
            flush(window);
            require(window.focused() && !window.elements().focused(), "The second hosted window replaced the first one");
            tab(window.hwnd());
            require(GetFocus() == second.hwnd(), "Tab did not go on from the first of two hosted windows");
            // With room for one of them, Tab scrolls the other out of view, which hands the focus back meanwhile.
            host->set_enabled(true);
            before->set_focusable(false);   // The first of the two is now the first tab stop.
            spacer->set_collapsed(true);
            scroll->set_layout({ElementLayout::Kind::scroll, layout::Axis::vertical, 0, 1, 40.f});
            flush(window);
            require(window.focus_element(*host) && GetFocus() == edit.hwnd() && !scroll->scroll_offset(), "Focus the first of two fields");
            tab(edit.hwnd());
            require(GetFocus() == second.hwnd() && scroll->scroll_offset() > 0 && IsWindowVisible(second.hwnd()) && !shown(),
                "Tab did not reach the hosted window that it scrolled into view");
            scroll->set_layout({ElementLayout::Kind::scroll, layout::Axis::vertical, 0, 1, 100.f});
            before->set_focusable(true);
            spacer->set_collapsed(false);
            content->remove(*next);
            flush(window);
        }
        {
            // In a pane, that gets the focus back instead of the window around it, and Tab goes on there.
            Window frame{app, L"Frame", 240, 160};
            const auto fields = std::make_shared<Element>(ElementLayout{Kind::stack});
            ElementWindow pane{app, L"Pane", 200, 120, fields, frame.hwnd()};
            const auto start = std::make_shared<Tile>(0x203040), end = std::make_shared<Tile>(0x406080);
            for (const auto& item : {start, end}) {
                item->set_preferred_size({100, 20});
                item->set_focusable(true);
                fields->add(item);
            }
            frame.show(SW_SHOWNORMAL);
            enum class Lose { disabled, wrapper_disabled, removed, destroyed, destroyed_in_front, disabled_with_tab };
            for (const auto lose : {Lose::disabled, Lose::wrapper_disabled, Lose::removed, Lose::destroyed, Lose::destroyed_in_front, Lose::disabled_with_tab}) {
                std::optional<Window> wrapper;
                if (lose == Lose::wrapper_disabled) { wrapper.emplace(app, L"Wrapper", 100, 20, pane.hwnd()); }
                NativeControl field{wrapper ? *wrapper : pane, L"EDIT", WS_TABSTOP | WS_VISIBLE | ES_AUTOHSCROLL};
                const auto middle = std::make_shared<HostedWindow>(wrapper ? wrapper->hwnd() : field.hwnd());
                middle->set_preferred_size({100, 20});
                fields->insert(1, middle);
                flush(pane);
                // A press moves the focus from the element after the field straight into it.
                require(pane.focus_element(*end), "Focus an element in the pane");
                SetFocus(field.hwnd());
                const bool background = lose <= Lose::destroyed;
                if (background) { other.focus(); }
                BYTE keys[256]{};
                GetKeyboardState(keys);
                keys[VK_TAB] = lose == Lose::disabled_with_tab ? 0x80 : 0;
                SetKeyboardState(keys);
                if (lose == Lose::removed) { fields->remove(*middle); }
                if (lose == Lose::disabled || lose == Lose::wrapper_disabled || lose == Lose::disabled_with_tab) { middle->set_enabled(false); }
                else { THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(field.hwnd())); }
                flush(pane);
                if (lose != Lose::removed) { fields->remove(*middle); }
                flush(pane);
                keys[VK_TAB] = 0;
                SetKeyboardState(keys);
                if (background) { SetActiveWindow(frame.hwnd()); }
                require(pane.focused() && !pane.elements().focused(), "The pane did not get the focus of its field back, or gave it to another element");
                SendMessageW(pane.hwnd(), WM_KEYDOWN, VK_TAB, 0);
                require(end->focused(), "Tab did not go on in the pane");
            }
            // Tab leaves a native control whose focus is in a window inside it through the pane, here its own only stop.
            NativeControl box{pane, L"COMBOBOX", WS_TABSTOP | WS_VISIBLE | CBS_DROPDOWN};
            const auto middle = std::make_shared<HostedWindow>(box.hwnd());
            middle->set_preferred_size({100, 20});
            fields->insert(1, middle);
            flush(pane);
            for (const bool backwards : {false, true}) {
                require(pane.focus_element(*middle) && IsChild(box.hwnd(), GetFocus()), "Focus the edit inside a combo box");
                BYTE keys[256]{};
                GetKeyboardState(keys);
                keys[VK_TAB] = 0x80;
                keys[VK_SHIFT] = backwards ? 0x80 : 0;
                SetKeyboardState(keys);
                MSG message{};
                message.hwnd = GetFocus();
                message.message = WM_KEYDOWN;
                message.wParam = VK_TAB;
                require(IsDialogMessageW(frame.hwnd(), &message), "The dialog manager did not take Tab");
                flush(pane);
                testing::reset_keyboard();
                require((backwards ? end : start)->focused(), "Tab did not leave a combo box");
            }
            window.focus();
        }
        require(window.focus_element(*host) && GetFocus() == edit.hwnd(), "Return to the hosted window");

        after->set_focusable(false);
        tab(edit.hwnd());
        require(before->focused(), "Tab from the last hosted child did not wrap");
        NativeControl outside{window, L"EDIT", WS_TABSTOP | WS_VISIBLE};
        outside.set_bounds({0, 130, 100, 20});
        require(window.focus_element(*host), "Return to the hosted child");
        tab(edit.hwnd());
        require(GetFocus() == outside.hwnd(), "Tab wrapped despite an outside native tab stop");
        require(window.focus_element(*host), "Refocus before removal");

        content->remove(*host);
        flush(window);
        require(!shown() && GetFocus() != edit.hwnd(), "A removed hosted window kept its place or the focus");

        // Deferred focus_element from a layout hook moves native focus between hosted windows once
        // layout settles, and cancelling pending focus with focus(nullptr) leaves native focus alone.
        {
            struct LayoutRoot final : Element {
                LayoutRoot() : Element(ElementLayout{Kind::stack}) { observe_layout(); }
                std::function<void()> act;
                void on_layout_updated() override { if (const auto once = std::exchange(act, {})) { once(); } }
            };
            auto lroot = std::make_shared<LayoutRoot>();
            ElementWindow lwin{app, L"Deferred hosted focus", 200, 120, lroot};
            NativeControl editA{lwin, L"EDIT", WS_TABSTOP | WS_VISIBLE | ES_AUTOHSCROLL};
            NativeControl editB{lwin, L"EDIT", WS_TABSTOP | WS_VISIBLE | ES_AUTOHSCROLL};
            auto hostA = std::make_shared<HostedWindow>(editA.hwnd());
            auto hostB = std::make_shared<HostedWindow>(editB.hwnd());
            hostA->set_preferred_size({120, 30});
            hostB->set_preferred_size({120, 30});
            lroot->add(hostA);
            lroot->add(hostB);
            lwin.show(SW_SHOWNORMAL);
            flush(lwin);
            require(lwin.focus_element(*hostA) && GetFocus() == editA.hwnd(), "Focus first hosted edit");
            bool queued{};
            lroot->act = [&] { queued = lwin.focus_element(*hostB); };
            lroot->add(std::make_shared<Element>());
            flush(lwin);
            require(queued && GetFocus() == editB.hwnd() && !lwin.elements().focused(),
                "Deferred focus_element from a layout hook did not transfer native focus to the second hosted edit");
            lroot->act = [&] {
                (void)lwin.focus_element(*hostA);
                (void)lwin.elements().focus(nullptr);
            };
            lroot->add(std::make_shared<Element>());
            flush(lwin);
            require(GetFocus() == editB.hwnd(), "Cancelled deferred focus_element still moved native focus");
        }
    }
    app.close();
    return 0;
}

int visuals(const testing::Options& options) {
    Application app{options.warp};
    {
        auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto before = std::make_shared<Tile>(0x203040);
        before->set_preferred_size({100, 20});
        auto scroll = std::make_shared<Element>(ElementLayout{Kind::scroll, layout::Axis::vertical, 0, 1, 100.f});
        auto content = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto spacer = std::make_shared<Element>();
        spacer->set_preferred_size({100, 30});
        // The visual lies over a tile, which keeps the pointer.
        auto layer = std::make_shared<Element>(ElementLayout{Kind::overlay});
        auto under = std::make_shared<Tile>(0x406080);
        under->set_preferred_size({120, 40});
        auto tail = std::make_shared<Element>();
        tail->set_preferred_size({100, 200});
        const auto sprite = app.compositor().CreateSpriteVisual();
        sprite.RelativeSizeAdjustment({1, 1});
        sprite.Brush(app.compositor().CreateColorBrush({255, 255, 0, 0}));
        auto host = std::make_shared<HostedVisual>(sprite);
        layer->add(under);
        layer->add(host);
        content->add(spacer);
        content->add(layer);
        content->add(tail);
        scroll->add(content);
        root->add(before);
        root->add(scroll);
        ElementWindow window{app, L"Hosted visuals", 200, 160, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);

        // The scroll viewport spans 20 to 120 DIPs; the visual's element starts 30 DIPs into it.
        const auto frame = sprite.Parent();
        require(frame && frame.Parent() == window.composition_target().root() && frame.IsVisible() &&
            frame.Offset().y == 50 && frame.Size().y == 40 && frame.Size().x == window.client_bounds().width,
            "Hosted visual placement");
        const auto clip = frame.Clip().as<composition::InsetClip>();
        require(clip.TopInset() == 0 && clip.BottomInset() == 0, "An unclipped hosted visual was clipped");
        require(window.elements().hit_test({10, 60}) == under.get(), "A hosted visual took the pointer");
        scroll->set_scroll_offset(40);
        flush(window);
        require(frame.Offset().y == 10 && clip.TopInset() == 10 && clip.BottomInset() == 0 && frame.IsVisible(),
            "Scrolling did not move the hosted visual or clip it to the viewport");
        scroll->set_scroll_offset(80);
        flush(window);
        require(!frame.IsVisible(), "A scrolled-out hosted visual was left visible");
        scroll->set_scroll_offset(0);
        flush(window);
        require(frame.IsVisible() && frame.Offset().y == 50 && clip.TopInset() == 0, "Revealing a hosted visual kept its old place");
        layer->remove(*host);
        flush(window);
        require(!frame.IsVisible(), "A detached hosted visual was left visible");
        host.reset();
        require(!frame.Parent() && !sprite.Parent(), "A destroyed hosted visual left its visual in the window");
    }
    return 0;
}

int snapshot(const testing::Options& options) {
    Application app{options.warp};
    {
        auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto top = std::make_shared<Tile>(0x203040);
        top->set_preferred_size({100, 20});
        auto bottom = std::make_shared<Tile>(0x406080);
        bottom->set_preferred_size({100, 40});
        root->add(top);
        root->add(bottom);
        ElementWindow window{app, L"Snapshots", 200, 100, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        // From 10 DIPs down: the top tile's last 10 DIPs, then the bottom tile.
        const auto scale = window.scale();
        const auto expected_pixels = [scale](float dips) {
            const double scaled = static_cast<double>(dips) * scale;
            return static_cast<float>(std::max(1.0, std::ceil(scaled - std::max(1e-4, scaled * 1e-6))));
        };
        const auto sprite = window.snapshot({10, 10, 50, 30});
        const auto brush = sprite.Brush().as<composition::CompositionSurfaceBrush>();
        const auto surface = brush.Surface().as<composition::CompositionDrawingSurface>();
        const auto expectedW = expected_pixels(50);
        const auto expectedH = expected_pixels(30);
        require(!sprite.Parent() && brush.Stretch() == composition::CompositionStretch::Fill &&
            surface.Size().Width == expectedW && surface.Size().Height == expectedH &&
            sprite.Size().x == expectedW / scale && sprite.Size().y == expectedH / scale,
            "Snapshot size or stretch");
        const auto px = [&](float dips) { return static_cast<LONG>(std::lround(dips * scale)); };
        require(testing::matches(testing::surface_pixel(app, surface, px(2), px(2)), 0x203040) &&
            testing::matches(testing::surface_pixel(app, surface, px(2), px(20)), 0x406080),
            "The snapshot did not picture the area");
        top->color = 0xc03020;
        top->invalidate();
        flush(window);
        require(testing::matches(testing::surface_pixel(app, surface, px(2), px(2)), 0x203040),
            "The snapshot followed a later change");

        // Fractional areas keep 1:1 surface pixels (Fill + whole pixels / scale) instead of shrinking.
        const auto fractional = window.snapshot({10, 10, 50.3f, 30.4f});
        const auto fracBrush = fractional.Brush().as<composition::CompositionSurfaceBrush>();
        const auto fracSurface = fracBrush.Surface().as<composition::CompositionDrawingSurface>();
        const auto fracW = expected_pixels(50.3f);
        const auto fracH = expected_pixels(30.4f);
        require(fracBrush.Stretch() == composition::CompositionStretch::Fill &&
            fracSurface.Size().Width == fracW && fracSurface.Size().Height == fracH &&
            fractional.Size().x == fracW / scale && fractional.Size().y == fracH / scale,
            "Fractional snapshot did not match its surface pixels 1:1");

        // Whole-window client_bounds() and +1 ULP float noise must not grow by an extra pixel.
        const auto clientPx = window.client_pixels();
        const auto whole = window.snapshot(window.client_bounds());
        const auto wholeSurface = whole.Brush().as<composition::CompositionSurfaceBrush>().Surface()
            .as<composition::CompositionDrawingSurface>();
        require(wholeSurface.Size().Width == static_cast<float>(clientPx.cx) &&
            wholeSurface.Size().Height == static_cast<float>(clientPx.cy) &&
            whole.Size().x == static_cast<float>(clientPx.cx) / scale &&
            whole.Size().y == static_cast<float>(clientPx.cy) / scale,
            "Whole-window snapshot did not match client_pixels()");
        const float exactPxW = static_cast<float>(std::max<LONG>(1, std::lround(50.0f * scale)));
        const float exactPxH = static_cast<float>(std::max<LONG>(1, std::lround(30.0f * scale)));
        const float noisyW = std::nextafter(exactPxW / scale, exactPxW / scale + 1.0f);
        const float noisyH = std::nextafter(exactPxH / scale, exactPxH / scale + 1.0f);
        const auto noisy = window.snapshot({10, 10, noisyW, noisyH});
        const auto noisySurface = noisy.Brush().as<composition::CompositionSurfaceBrush>().Surface()
            .as<composition::CompositionDrawingSurface>();
        require(noisySurface.Size().Width == exactPxW && noisySurface.Size().Height == exactPxH &&
            noisy.Size().x == exactPxW / scale && noisy.Size().y == exactPxH / scale,
            "Float32 round-trip noise added an extra snapshot pixel");

        bool rejected{};
        try { (void)window.snapshot({0, 0, 0, 10}); } catch (const std::invalid_argument&) { rejected = true; }
        require(rejected, "An empty area was accepted");
    }
    // If graphics recreation during a snapshot retry closes the window, the retry stops before
    // creating a surface or painting the closed tree.
    {
        struct LosingTile final : Element {
            bool failOnce{};
            unsigned paints{};
            void paint(ScopedSurfaceDraw& draw) override {
                ++paints;
                if (std::exchange(failOnce, false)) {
                    throw winrt::hresult_error{DXGI_ERROR_DEVICE_REMOVED};
                }
                const auto b = bounds();
                draw.context()->FillRectangle({0, 0, b.width, b.height}, draw.solid_brush(0x203040));
            }
        };
        struct ClosingWindow final : ElementWindow {
            using ElementWindow::ElementWindow;
            bool closeOnRecreate{};
            unsigned recreated{};
            void on_graphics_recreated() override {
                ++recreated;
                if (closeOnRecreate && hwnd()) { THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(hwnd())); }
            }
        };
        auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto losing = std::make_shared<LosingTile>();
        losing->set_preferred_size({80, 40});
        root->add(losing);
        ClosingWindow closing{app, L"Snapshot device loss", 160, 80, root};
        closing.show(SW_SHOWNOACTIVATE);
        flush(closing);
        const auto paintsBefore = losing->paints;
        losing->failOnce = true;
        closing.closeOnRecreate = true;
        bool closedRejected{};
        try {
            (void)closing.snapshot({0, 0, 80, 40});
        } catch (const wil::ResultException& e) {
            closedRejected = e.GetErrorCode() == HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
        }
        require(closedRejected && closing.recreated == 1 && !closing.hwnd() && losing->paints == paintsBefore + 1,
            "Snapshot retry did not stop after graphics recreation closed the window");
    }
    app.close();
    return 0;
}

// Layout runs before a window's surface is opened for drawing, so a layout hook can draw a surface
// of its own (only one can be drawn at a time) even when the layout is still pending at the paint.
int layout_draws(const testing::Options& options) {
    Application app{options.warp};
    {
        auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto drawn = std::make_shared<SelfDrawn>(app);
        drawn->set_preferred_size({50, 10});
        auto tile = std::make_shared<Tile>(0x203040);
        tile->set_preferred_size({100, 20});
        root->add(drawn);
        root->add(tile);
        struct PaintWindow : ElementWindow {
            using ElementWindow::ElementWindow;
            using ElementWindow::paint_at_size;
        };
        PaintWindow window{app, L"Layout that draws", 200, 100, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        // A rejected layout must not have resized (and discarded) the previous surface.
        const auto previous = window.composition_target().logical_size();
        const auto client = window.client_pixels();
        const SIZE next{client.cx + 40, client.cy + 20};
        drawn->failLayout = true;
        require(testing::throws<std::runtime_error>([&] { window.paint_at_size(next); }) &&
                window.composition_target().logical_size().x == previous.x, "Surface resized before layout completed");
        drawn->failLayout = false;
        window.paint_at_size(next);
        require(root->bounds().width == window.composition_target().logical_size().x &&
                root->bounds().width > previous.x, "Layout and resized drawing surface disagreed");
        window.paint_at_size(client);
        const auto before = drawn->draws;
        // The change is still waiting for the tree's update message when the window paints.
        drawn->set_preferred_size({60, 12});
        window.invalidate({0, 0, 100, 40});
        UpdateWindow(window.hwnd());
        window.rethrow_callback_error();
        require(drawn->draws > before, "The layout hook did not run for the paint");
        require(testing::matches(testing::surface_pixel(app, drawn->surface, 1, 1), 0x30A050), "The hook's surface was not drawn");
        const auto px = [&](float dips) { return static_cast<LONG>(std::lround(dips * window.scale())); };
        require(testing::matches(testing::surface_pixel(app, window.composition_target().surface(), px(2), px(16)), 0x203040),
            "The window was not painted after the hook drew");
        const auto painted = drawn->draws;
        drawn->set_preferred_size({70, 14});
        const auto sprite = window.snapshot({0, 0, 100, 40});
        const auto surface = sprite.Brush().as<composition::CompositionSurfaceBrush>().Surface()
            .as<composition::CompositionDrawingSurface>();
        require(drawn->draws > painted && sprite.Size().x == surface.Size().Width / window.scale() &&
            sprite.Size().x >= 100.0f - 1e-3f, "The layout hook did not run for the snapshot");
        flush(window);
    }
    app.close();
    return 0;
}

// A handler of the layout closes the window around it. The layout runs with the update message, a resize or the
// painting, and none of them may go on with the window.
int layout_closes(const testing::Options& options) {
    struct Reader final : Element {
        Reader() { observe_layout(); }
        std::function<void()> act;
        unsigned presses{};
        void on_layout_updated() override { if (const auto once = std::exchange(act, {})) { once(); } }
        bool on_pointer(const PointerEvent& e) override {
            if (e.kind == PointerEvent::Kind::down) { ++presses; }
            return false;
        }
    };
    struct TrackedTile final : Tile {
        using Tile::Tile;
        unsigned presses{}, focusGained{};
        std::function<void()> onFocus;
        bool on_pointer(const PointerEvent& e) override {
            if (e.kind != PointerEvent::Kind::down) { return false; }
            ++presses;
            lastPress = e.position;
            return true;
        }
        void on_focus_changed(bool gained) override {
            if (!gained) { return; }
            ++focusGained;
            if (const auto once = std::exchange(onFocus, {})) { once(); }
        }
    };
    enum class By { update, resize, paint, press, press_focused, focus, snapshot };
    testing::reset_keyboard();
    Application app{options.warp};
    for (const bool hosted : {false, true}) {
        for (const auto by : {By::update, By::resize, By::paint, By::press, By::press_focused, By::focus, By::snapshot}) {
            if (hosted && by == By::press_focused) { continue; }
            const auto root = std::make_shared<Reader>();
            const auto target = std::make_shared<TrackedTile>(0x406080);
            target->set_preferred_size({80, 30});
            target->set_focusable(true);
            root->add(target);
            ElementWindow window{app, L"Layout that closes", 200, 120, root};
            NativeControl edit{window, L"EDIT", WS_TABSTOP | WS_VISIBLE | ES_AUTOHSCROLL};
            if (hosted) { root->add(std::make_shared<HostedWindow>(edit.hwnd())); }
            window.show(by == By::press_focused ? SW_SHOWNORMAL : SW_SHOWNOACTIVATE);
            flush(window);
            if (by == By::press_focused) {
                window.focus();
                require(window.focused(), "Focused press test window did not take focus");
            }
            root->act = [&] { THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd())); };
            if (by == By::resize) {
                THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(window.hwnd(), nullptr, 0, 0, 300, 200, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
            } else if (by == By::press || by == By::press_focused) {
                root->add(std::make_shared<Tile>(0x203040));
                SendMessageW(window.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 10));
                window.rethrow_callback_error();
                require(target->presses == 0 && root->presses == 0, "A left press reached a window closed during layout");
            } else if (by == By::focus) {
                root->add(std::make_shared<Tile>(0x203040));
                require(!window.focus_element(*target) && !window.elements().focused() &&
                    !target->focused() && target->focusGained == 0,
                    "focus_element succeeded or left retained focus after layout closed the window");
            } else if (by == By::snapshot) {
                root->add(std::make_shared<Tile>(0x203040));
                require(testing::rejects(HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE),
                    [&] { (void)window.snapshot({0, 0, 20, 20}); }),
                    "snapshot did not report invalid window handle when layout closed the window");
                require(testing::rejects(HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE),
                    [&] { (void)window.snapshot({0, 0, 20, 20}); }),
                    "snapshot accepted an already-closed window");
            } else {
                root->add(std::make_shared<Tile>(0x203040));
                if (by == By::paint) { window.invalidate(); UpdateWindow(window.hwnd()); }
            }
            flush(window);
            require(!window.hwnd(), "The layout did not close the window");
        }
    }
    // Direct layout, focus, hit-test, pointer, UIA hit-test, and snapshot calls outside window_proc
    // must defer Application::retire until the outer operation finishes unwinding.
    enum class DirectRetire { layout_hook, deferred_focus, focus_element, snapshot, hit_test, move_focus, pointer, uia_hit_test };
    for (const auto mode : {DirectRetire::layout_hook, DirectRetire::deferred_focus,
                            DirectRetire::focus_element, DirectRetire::snapshot,
                            DirectRetire::hit_test, DirectRetire::move_focus,
                            DirectRetire::pointer, DirectRetire::uia_hit_test}) {
        struct WatchedWindow final : ElementWindow {
            WatchedWindow(Application& a, std::shared_ptr<Element> r, bool& d)
                : ElementWindow(a, L"Direct retire", 200, 120, std::move(r)), destroyed(d) {}
            ~WatchedWindow() override { destroyed = true; }
            bool& destroyed;
        };
        bool destroyed{}, dispatchingDuring{}, aliveDuring{};
        const auto root = std::make_shared<Reader>();
        const auto target = std::make_shared<TrackedTile>(0x406080);
        target->set_preferred_size({80, 30});
        target->set_focusable(true);
        root->add(target);
        auto win = std::make_unique<WatchedWindow>(app, root, destroyed);
        auto* raw = win.get();
        raw->show(SW_SHOWNOACTIVATE);
        flush(*raw);
        auto retireNow = [&] {
            dispatchingDuring = raw->dispatching();
            app.retire(std::move(win));
            aliveDuring = !destroyed;
        };
        if (mode == DirectRetire::layout_hook) {
            root->act = retireNow;
            root->add(std::make_shared<Tile>(0x203040));
            raw->elements().update_layout();
        } else if (mode == DirectRetire::deferred_focus) {
            target->onFocus = retireNow;
            root->act = [&] { (void)raw->focus_element(*target); };
            root->add(std::make_shared<Tile>(0x203040));
            raw->elements().update_layout();
        } else if (mode == DirectRetire::focus_element) {
            target->onFocus = retireNow;
            (void)raw->focus_element(*target);
        } else if (mode == DirectRetire::snapshot) {
            root->act = retireNow;
            root->add(std::make_shared<Tile>(0x203040));
            (void)raw->snapshot({0, 0, 20, 20});
        } else if (mode == DirectRetire::hit_test) {
            root->act = retireNow;
            root->add(std::make_shared<Tile>(0x203040));
            require(raw->elements().hit_test({10, 10}) == nullptr,
                "Direct hit_test returned a dangling element from a retiring window");
        } else if (mode == DirectRetire::move_focus) {
            root->act = retireNow;
            root->add(std::make_shared<Tile>(0x203040));
            (void)raw->elements().move_focus();
        } else if (mode == DirectRetire::pointer) {
            root->act = retireNow;
            root->add(std::make_shared<Tile>(0x203040));
            (void)raw->elements().pointer({PointerEvent::Kind::move, {10, 10}});
        } else {
            (void)SendMessageW(raw->hwnd(), WM_GETOBJECT, 0, UiaRootObjectId);
            wil::com_ptr<IRawElementProviderFragmentRoot> fragmentRoot;
            require(raw->automation_provider() &&
                SUCCEEDED(raw->automation_provider()->QueryInterface(IID_PPV_ARGS(fragmentRoot.put()))),
                "ElementWindow did not provide a UIA fragment root");
            POINT screen{10, 10};
            ClientToScreen(raw->hwnd(), &screen);
            root->act = retireNow;
            root->add(std::make_shared<Tile>(0x203040));
            wil::com_ptr<IRawElementProviderFragment> hit;
            (void)fragmentRoot->ElementProviderFromPoint(static_cast<double>(screen.x), static_cast<double>(screen.y), hit.put());
        }
        require(dispatchingDuring && aliveDuring && destroyed,
            "Direct layout, focus, hit-test, pointer, UIA, or snapshot call destroyed a retired window early or leaked it");
    }

    // Deferred retained focus requested before DestroyWindow, Tab when layout closes the window, and a
    // two-layout positional context_menu closure must all stop before focusing or firing callbacks.
    {
        // 1. tree.focus(target) followed by DestroyWindow() inside a layout hook.
        const auto root = std::make_shared<Reader>();
        const auto target = std::make_shared<TrackedTile>(0x406080);
        target->set_preferred_size({80, 30});
        target->set_focusable(true);
        root->add(target);
        ElementWindow window{app, L"Deferred focus close", 200, 120, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        root->act = [&] {
            (void)window.elements().focus(target.get());
            THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd()));
        };
        root->add(std::make_shared<Tile>(0x203040));
        flush(window);
        require(!window.hwnd() && !window.elements().focused() && !target->focused() && target->focusGained == 0,
            "Deferred retained focus survived host window closure");
    }
    {
        // 2. Tab when pending layout closes the window.
        const auto root = std::make_shared<Reader>();
        const auto target = std::make_shared<TrackedTile>(0x406080);
        target->set_preferred_size({80, 30});
        target->set_focusable(true);
        root->add(target);
        ElementWindow window{app, L"Tab close", 200, 120, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        root->act = [&] { THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd())); };
        root->add(std::make_shared<Tile>(0x203040));
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_TAB, 0);
        require(!window.hwnd() && !window.elements().focused() && !target->focused() && target->focusGained == 0,
            "Tab focused an element after layout closed the window");
    }
    {
        // 3. Two-layout positional context_menu: first update_layout runs deferred focus which dirties
        // layout again, and hit_test runs the second layout pass that closes the window.
        const auto root = std::make_shared<Reader>();
        const auto target = std::make_shared<TrackedTile>(0x406080);
        target->set_preferred_size({80, 30});
        target->set_focusable(true);
        unsigned menus{};
        target->menu = [&](const ContextMenuEvent&) { ++menus; return true; };
        root->add(target);
        ElementWindow window{app, L"Context menu two-pass close", 200, 120, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        target->onFocus = [&] {
            root->act = [&] { THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd())); };
            root->add(std::make_shared<Tile>(0x203040));
        };
        root->act = [&] { (void)window.elements().focus(target.get()); };
        root->add(std::make_shared<Tile>(0x203040));
        require(!window.elements().context_menu(layout::Point{10, 10}) && !window.hwnd() && menus == 0,
            "Positional context_menu fired after a second layout pass closed the window");
    }
    {
        // 4. Two-layout snapshot: deferred focus dirties layout again and closes the window before draw.
        const auto root = std::make_shared<Reader>();
        const auto target = std::make_shared<TrackedTile>(0x406080);
        target->set_preferred_size({80, 30});
        target->set_focusable(true);
        root->add(target);
        ElementWindow window{app, L"Snapshot two-pass close", 200, 120, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);
        target->onFocus = [&] {
            root->act = [&] { THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd())); };
            root->add(std::make_shared<Tile>(0x203040));
        };
        root->act = [&] { (void)window.elements().focus(target.get()); };
        root->add(std::make_shared<Tile>(0x203040));
        require(testing::rejects(HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE),
            [&] { (void)window.snapshot({0, 0, 20, 20}); }) && !window.hwnd(),
            "snapshot did not settle follow-up layout or report invalid window handle");
    }
    {
        // 5. Child pointer/wheel handler closing the host window and returning false must stop bubbling
        // and wheel fallback before reaching ancestor handlers or scrolling.
        for (const bool wheel : {false, true}) {
            struct ClosingChild final : Element {
                std::function<void()> onInput;
                bool on_pointer(const PointerEvent&) override {
                    if (const auto once = std::exchange(onInput, {})) { once(); }
                    return false;
                }
            };
            auto root = std::make_shared<Reader>();
            root->set_layout({Kind::scroll});
            auto child = std::make_shared<ClosingChild>();
            child->set_preferred_size({80, 300});
            root->add(child);
            ElementWindow window{app, L"Bubble close", 200, 120, root};
            window.show(SW_SHOWNOACTIVATE);
            flush(window);
            child->onInput = [&] { THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd())); };
            if (wheel) {
                require(!window.elements().pointer({PointerEvent::Kind::wheel, {10, 10}, PointerEvent::Button::none, -1}) &&
                    !window.hwnd() && root->scroll_offset() == 0,
                    "Wheel fallback scrolled a window after a child pointer handler closed it");
            } else {
                require(!window.elements().pointer({PointerEvent::Kind::down, {10, 10}, PointerEvent::Button::left}) &&
                    !window.hwnd() && root->presses == 0,
                    "Pointer event continued bubbling to ancestor after a child closed the window");
            }
        }
    }
    {
        // 6. Retiring the window inside claims_pointer() during direct hit_test, or inside
        // on_graphics_recreated() during notify_graphics_recreated(), must defer destruction safely.
        struct WatchedWindow final : ElementWindow {
            WatchedWindow(Application& a, std::shared_ptr<Element> r, bool& d)
                : ElementWindow(a, L"Callback retire", 200, 120, std::move(r)), destroyed(d) {}
            ~WatchedWindow() override { destroyed = true; }
            bool& destroyed;
        };
        struct ClaimingTile final : Element {
            std::function<void()> onClaim, onRecreate;
            bool claims_pointer(layout::Point) const override {
                if (onClaim) { onClaim(); }
                return true;
            }
            void on_graphics_recreated() noexcept override {
                if (onRecreate) { onRecreate(); }
            }
        };
        for (const bool graphics : {false, true}) {
            bool destroyed{}, dispatchingDuring{}, aliveDuring{};
            auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
            auto first = std::make_shared<ClaimingTile>();
            first->set_preferred_size({80, 30});
            auto second = std::make_shared<ClaimingTile>();
            second->set_preferred_size({80, 30});
            root->add(first);
            root->add(second);
            auto win = std::make_unique<WatchedWindow>(app, root, destroyed);
            auto* raw = win.get();
            raw->show(SW_SHOWNOACTIVATE);
            flush(*raw);
            auto retireNow = [&] {
                if (!win) { return; }
                dispatchingDuring = raw->dispatching();
                app.retire(std::move(win));
                aliveDuring = !destroyed;
            };
            if (graphics) {
                first->onRecreate = retireNow;
                raw->elements().notify_graphics_recreated();
            } else {
                first->onClaim = retireNow;
                require(raw->elements().hit_test({10, 10}) == nullptr,
                    "hit_test returned a dangling element after claims_pointer retired the window");
            }
            require(dispatchingDuring && aliveDuring && destroyed,
                "claims_pointer or notify_graphics_recreated destroyed a retired window early or leaked it");
        }
    }
    {
        // 7. Direct paint_at_size() retirement, two-layout paint_at_size() closure before draw,
        // focus closure inside scroll_item_start() during reveal, and direct retirement after HWND closure.
        struct DirectPaintWindow final : ElementWindow {
            DirectPaintWindow(Application& a, std::shared_ptr<Element> r, bool& d)
                : ElementWindow(a, L"Direct paint", 200, 120, std::move(r)), destroyed(d) {}
            ~DirectPaintWindow() override { destroyed = true; }
            using ElementWindow::paint_at_size;
            bool& destroyed;
        };
        {
            bool destroyed{}, dispatchingDuring{}, aliveDuring{};
            auto root = std::make_shared<Reader>();
            auto win = std::make_unique<DirectPaintWindow>(app, root, destroyed);
            auto* raw = win.get();
            raw->show(SW_SHOWNOACTIVATE);
            flush(*raw);
            const auto pixels = raw->client_pixels();
            root->act = [&] {
                dispatchingDuring = raw->dispatching();
                app.retire(std::move(win));
                aliveDuring = !destroyed;
            };
            root->add(std::make_shared<Tile>(0x203040));
            raw->paint_at_size(pixels);
            require(dispatchingDuring && aliveDuring && destroyed,
                "Direct paint_at_size destroyed a retired window early or leaked it");
        }
        {
            bool destroyed{};
            auto root = std::make_shared<Reader>();
            auto target = std::make_shared<TrackedTile>(0x406080);
            target->set_preferred_size({80, 30});
            target->set_focusable(true);
            root->add(target);
            DirectPaintWindow win{app, root, destroyed};
            win.show(SW_SHOWNOACTIVATE);
            flush(win);
            const auto paintsBefore = target->paints;
            const auto pixels = win.client_pixels();
            target->onFocus = [&] {
                root->act = [&] { THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(win.hwnd())); };
                root->add(std::make_shared<Tile>(0x203040));
            };
            root->act = [&] { (void)win.elements().focus(target.get()); };
            root->add(std::make_shared<Tile>(0x203040));
            win.paint_at_size(pixels);
            require(!win.hwnd() && target->paints == paintsBefore,
                "paint_at_size opened a draw after a follow-up layout pass closed the window");
        }
        {
            struct RevealClosingTile final : Tile {
                using Tile::Tile;
                unsigned focusGained{};
                mutable std::function<void()> onReveal;
                std::optional<double> scroll_item_start() const noexcept override {
                    if (const auto once = std::exchange(onReveal, {})) { once(); }
                    return {};
                }
                void on_focus_changed(bool gained) override { if (gained) { ++focusGained; } }
            };
            auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
            auto target = std::make_shared<RevealClosingTile>(0x406080);
            target->set_preferred_size({80, 30});
            target->set_focusable(true);
            root->add(target);
            ElementWindow win{app, L"Reveal close", 200, 120, root};
            const auto cleanup = win.on_destroy([&] { if (target->parent()) { root->remove(*target); } });
            win.show(SW_SHOWNOACTIVATE);
            flush(win);
            target->onReveal = [&] { (void)DestroyWindow(win.hwnd()); };
            require(!win.focus_element(*target) && !win.hwnd() && !target->parent() && !win.elements().focused() &&
                !target->focused() && target->focusGained == 0,
                "focus_element left retained focus or crashed after scroll_item_start detached the target");
        }
        {
            // Sole-owner next_focus() when candidate's or ancestor's scroll_item_start() closes the host
            // and on_destroy removes the tree's last owning reference to the candidate.
            struct RevealHook final : Element {
                explicit RevealHook(ElementLayout l = {}) : Element(l) {}
                mutable std::function<void()> onReveal;
                std::optional<double> scroll_item_start() const noexcept override {
                    if (const auto once = std::exchange(onReveal, {})) { once(); }
                    return {};
                }
            };
            for (const bool onAncestor : {false, true}) {
                auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
                auto container = std::make_shared<RevealHook>(ElementLayout{Kind::stack});
                std::shared_ptr<RevealHook> candidate{new RevealHook()};
                candidate->set_preferred_size({80, 30});
                candidate->set_focusable(true);
                auto* rawCandidate = candidate.get();
                std::weak_ptr<RevealHook> weakCandidate = candidate;
                container->add(std::move(candidate));
                root->add(container);
                ElementWindow win{app, L"Sole-owner next_focus reveal", 200, 120, root};
                const auto cleanup = win.on_destroy([&] {
                    if (rawCandidate->parent()) { container->remove(*rawCandidate); }
                });
                win.show(SW_SHOWNOACTIVATE);
                flush(win);
                (onAncestor ? container.get() : rawCandidate)->onReveal = [&] { (void)DestroyWindow(win.hwnd()); };
                require(win.elements().next_focus() == nullptr && !win.hwnd() && weakCandidate.expired(),
                    "next_focus accessed or returned a sole-owner candidate destroyed during reveal");
            }
        }
        {
            // Sole-owner hit_test() when child's claims_pointer() closes the host, on_destroy drops the
            // child's last owning reference, and claims_pointer() returns false.
            struct DestroyingClaim final : Element {
                mutable std::function<void()> onClaim;
                bool claims_pointer(layout::Point) const override {
                    if (const auto once = std::exchange(onClaim, {})) { once(); }
                    return false;
                }
            };
            auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
            std::shared_ptr<DestroyingClaim> child{new DestroyingClaim()};
            child->set_preferred_size({80, 30});
            auto* rawChild = child.get();
            std::weak_ptr<DestroyingClaim> weakChild = child;
            root->add(std::move(child));
            ElementWindow win{app, L"Sole-owner hit_test claim", 200, 120, root};
            const auto cleanup = win.on_destroy([&] {
                if (rawChild->parent()) { root->remove(*rawChild); }
            });
            win.show(SW_SHOWNOACTIVATE);
            flush(win);
            rawChild->onClaim = [&] { (void)DestroyWindow(win.hwnd()); };
            require(win.elements().hit_test({10, 10}) == nullptr && !win.hwnd() && weakChild.expired(),
                "hit_test continued traversing a sole-owner child destroyed during claims_pointer");
        }
        {
            // Sole-owner cursor_at() when child's cursor_at() closes the host, on_destroy drops the
            // child's last owning reference, and cursor_at() returns std::nullopt.
            struct DestroyingCursor final : Element {
                mutable std::function<void()> onCursor;
                std::optional<Cursor> cursor_at(layout::Point) const override {
                    if (const auto once = std::exchange(onCursor, {})) { once(); }
                    return std::nullopt;
                }
            };
            auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
            std::shared_ptr<DestroyingCursor> child{new DestroyingCursor()};
            child->set_preferred_size({80, 30});
            auto* rawChild = child.get();
            std::weak_ptr<DestroyingCursor> weakChild = child;
            root->add(std::move(child));
            ElementWindow win{app, L"Sole-owner cursor_at", 200, 120, root};
            const auto cleanup = win.on_destroy([&] {
                if (rawChild->parent()) { root->remove(*rawChild); }
            });
            win.show(SW_SHOWNOACTIVATE);
            flush(win);
            rawChild->onCursor = [&] { (void)DestroyWindow(win.hwnd()); };
            require(win.elements().cursor_at({10, 10}) == Cursor::arrow && !win.hwnd() && weakChild.expired(),
                "cursor_at accessed a sole-owner child destroyed during cursor lookup");
        }
        {
            // Nested hit_test() rebuilding parent's order_ vector during claims_pointer() must not
            // invalidate the outer hit() reverse iterator.
            struct RebuildingClaim final : Element {
                mutable std::function<void()> onClaim;
                bool claims_pointer(layout::Point) const override {
                    if (const auto once = std::exchange(onClaim, {})) { once(); }
                    return false;
                }
            };
            auto root = std::make_shared<Element>(ElementLayout{Kind::overlay});
            auto back = std::make_shared<Element>();
            back->set_preferred_size({80, 30});
            std::shared_ptr<RebuildingClaim> front{new RebuildingClaim()};
            front->set_preferred_size({80, 30});
            auto* rawFront = front.get();
            std::weak_ptr<RebuildingClaim> weakFront = front;
            root->add(back);
            root->add(std::move(front));
            ElementTree tree{root};
            tree.set_viewport({200, 120});
            tree.update_layout();
            rawFront->onClaim = [&] {
                root->remove(*rawFront);
                for (int i = 0; i < 32; ++i) {
                    auto filler = std::make_shared<Element>();
                    filler->set_preferred_size({80, 30});
                    root->add(std::move(filler));
                }
                (void)tree.hit_test({10, 10});
            };
            require(tree.hit_test({10, 10}) == nullptr && weakFront.expired(),
                "Nested hit_test order_ rebuild corrupted outer hit traversal");
        }
        {
            // If focused element A's scroll_item_start() removes A and focuses B during update_layout(),
            // update_layout() must not clear B's focus.
            struct FocusMovingReveal final : Element {
                mutable std::function<void()> onReveal;
                std::optional<double> scroll_item_start() const noexcept override {
                    if (const auto once = std::exchange(onReveal, {})) { once(); }
                    return {};
                }
            };
            auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
            auto first = std::make_shared<FocusMovingReveal>();
            first->set_preferred_size({80, 30});
            first->set_focusable(true);
            auto second = std::make_shared<Element>();
            second->set_preferred_size({80, 30});
            second->set_focusable(true);
            root->add(first);
            root->add(second);
            ElementTree tree{root};
            tree.set_viewport({200, 120});
            require(tree.focus(first.get()) && first->focused(), "Focus first before reveal redirect");
            first->onReveal = [&] {
                root->remove(*first);
                (void)tree.focus(second.get());
            };
            second->set_preferred_size({80, 32});
            tree.update_layout();
            require(second->focused() && tree.focused() == second.get(),
                "update_layout cleared focus established reentrantly during reveal");
        }
        {
            // Non-settling layout hooks must stop at the 16-pass limit in both snapshot() and paint_at_size().
            for (const bool snap : {false, true}) {
                struct Oscillating final : Element {
                    Oscillating() { observe_layout(); }
                    unsigned passes{};
                    float h{10};
                    void on_layout_updated() override {
                        ++passes;
                        h = h == 10 ? 11 : 10;
                        set_preferred_size({30, h});
                    }
                };
                bool destroyed{};
                auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
                auto osc = std::make_shared<Oscillating>();
                osc->set_preferred_size({30, 10});
                root->add(osc);
                DirectPaintWindow win{app, root, destroyed};
                win.show(SW_SHOWNOACTIVATE);
                const auto pixels = win.client_pixels();
                osc->passes = 0;
                osc->set_preferred_size({30, 12});
                if (snap) { (void)win.snapshot({0, 0, 20, 20}); }
                else { win.paint_at_size(pixels); }
                require(osc->passes == 16, "Non-settling layout exceeded the 16-pass limit in snapshot or paint_at_size");
            }
        }
        {
            // Direct update_layout() on a still-alive ElementWindow after its HWND has closed still defers retire.
            bool destroyed{}, dispatchingDuring{}, aliveDuring{};
            auto root = std::make_shared<Reader>();
            auto win = std::make_unique<DirectPaintWindow>(app, root, destroyed);
            auto* raw = win.get();
            raw->show(SW_SHOWNOACTIVATE);
            flush(*raw);
            THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(raw->hwnd()));
            root->act = [&] {
                dispatchingDuring = raw->dispatching();
                app.retire(std::move(win));
                aliveDuring = !destroyed;
            };
            root->add(std::make_shared<Tile>(0x203040));
            raw->elements().update_layout();
            require(dispatchingDuring && aliveDuring && destroyed,
                "Direct update_layout after HWND closure destroyed a retired window early or leaked it");
        }
        {
            // Direct scroll_into_view() when update_layout() or scroll_item_start() closes and retires
            // the window must keep the window and sole-owned element alive until returning false.
            struct RetiringScrollItem final : Element {
                mutable std::function<void()> onReveal;
                std::optional<double> scroll_item_start() const noexcept override {
                    if (const auto once = std::exchange(onReveal, {})) { once(); }
                    return {};
                }
            };
            bool destroyed{};
            auto root = std::make_shared<Element>(ElementLayout{Kind::scroll});
            auto inner = std::make_shared<Element>(ElementLayout{Kind::stack});
            std::shared_ptr<RetiringScrollItem> item{new RetiringScrollItem()};
            item->set_preferred_size({80, 40});
            auto* rawItem = item.get();
            std::weak_ptr<RetiringScrollItem> weakItem = item;
            inner->add(std::move(item));
            root->add(inner);
            auto win = std::make_unique<DirectPaintWindow>(app, root, destroyed);
            auto* rawWin = win.get();
            const auto cleanup = rawWin->on_destroy([&] {
                if (rawItem->parent()) { inner->remove(*rawItem); }
            });
            rawWin->show(SW_SHOWNOACTIVATE);
            flush(*rawWin);
            rawItem->onReveal = [&] {
                (void)DestroyWindow(rawWin->hwnd());
                app.retire(std::move(win));
            };
            require(!rawItem->scroll_into_view() && destroyed && weakItem.expired(),
                "scroll_into_view mishandled window retirement or sole-owner detachment");
        }
        {
            // WM_CHAR reassembles UTF-16 surrogate pairs, drops 0x7F and unpaired surrogates,
            // drops pairs across focus changes, and WM_UNICHAR delivers complete characters.
            struct TextSink final : Element {
                TextSink() { set_focusable(true); set_preferred_size({80, 30}); }
                std::vector<std::wstring> calls;
                bool on_text_input(std::wstring_view text) override {
                    calls.emplace_back(text);
                    return true;
                }
            };
            auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
            auto first = std::make_shared<TextSink>();
            auto second = std::make_shared<TextSink>();
            root->add(first);
            root->add(second);
            ElementWindow win{app, L"Text input surrogates", 200, 120, root};
            win.show(SW_SHOWNOACTIVATE);
            flush(win);
            require(win.focus_element(*first), "Focus first text sink");

            SendMessageW(win.hwnd(), WM_CHAR, 0xD83D, 0);
            require(first->calls.empty(), "High surrogate was dispatched alone");
            SendMessageW(win.hwnd(), WM_CHAR, 0xDE00, 0);
            require(first->calls == std::vector<std::wstring>{L"\xD83D\xDE00"},
                "UTF-16 surrogate pair was not reassembled into one on_text_input call");

            first->calls.clear();
            SendMessageW(win.hwnd(), WM_CHAR, 0x7F, 0);   // Ctrl+Backspace DEL
            SendMessageW(win.hwnd(), WM_CHAR, 0xDE00, 0); // Orphaned low surrogate
            require(first->calls.empty(), "DEL or orphaned low surrogate reached on_text_input");

            SendMessageW(win.hwnd(), WM_CHAR, 0xD83D, 0); // Orphaned high surrogate
            SendMessageW(win.hwnd(), WM_CHAR, L'a', 0);
            require(first->calls == std::vector<std::wstring>{L"a"},
                "Orphaned high surrogate corrupted subsequent BMP input");

            // A focus transition between high and low surrogate (even A -> B -> A) drops the stale half.
            first->calls.clear();
            SendMessageW(win.hwnd(), WM_CHAR, 0xD83D, 0);
            require(win.focus_element(*second) && win.focus_element(*first), "Switch focus between surrogates");
            SendMessageW(win.hwnd(), WM_CHAR, 0xDE00, 0);
            require(first->calls.empty() && second->calls.empty(),
                "Stale high surrogate survived a focus transition");

            // Window focus loss and window disable both clear any pending high surrogate.
            first->calls.clear();
            SendMessageW(win.hwnd(), WM_CHAR, 0xD83D, 0);
            SetFocus(nullptr);
            SetFocus(win.hwnd());
            SendMessageW(win.hwnd(), WM_CHAR, 0xDE00, 0);
            require(first->calls.empty(), "Pending high surrogate survived window focus loss");

            require(win.focus_element(*first), "Refocus first before disable surrogate check");
            SendMessageW(win.hwnd(), WM_CHAR, 0xD83D, 0);
            EnableWindow(win.hwnd(), FALSE);
            EnableWindow(win.hwnd(), TRUE);
            require(win.focus_element(*first), "Refocus first after re-enable");
            SendMessageW(win.hwnd(), WM_CHAR, 0xDE00, 0);
            require(first->calls.empty(), "Pending high surrogate survived window disable");

            // WM_UNICHAR advertises support and delivers supplementary code points cleanly.
            require(SendMessageW(win.hwnd(), WM_UNICHAR, UNICODE_NOCHAR, 0) == TRUE,
                "WM_UNICHAR UNICODE_NOCHAR did not return TRUE");
            SendMessageW(win.hwnd(), WM_UNICHAR, 0x1F600, 0);
            SendMessageW(win.hwnd(), WM_UNICHAR, 0x7F, 0);
            SendMessageW(win.hwnd(), WM_UNICHAR, 0xD83D, 0);
            require(first->calls == std::vector<std::wstring>{L"\xD83D\xDE00"},
                "WM_UNICHAR did not deliver valid code points or let invalid ones through");

            // Shift + WM_MOUSEWHEEL scrolls a horizontal scroll container using SPI_GETWHEELSCROLLCHARS.
            auto hScroll = std::make_shared<Element>(ElementLayout{Kind::scroll, layout::Axis::horizontal});
            auto wide = std::make_shared<Tile>(0x334455);
            wide->set_preferred_size({600, 60});
            hScroll->add(wide);
            ElementWindow wheelWin{app, L"Shift wheel", 160, 80, hScroll};
            wheelWin.show(SW_SHOWNOACTIVATE);
            flush(wheelWin);
            UINT scrollChars = 3;
            (void)SystemParametersInfoW(SPI_GETWHEELSCROLLCHARS, 0, &scrollChars, 0);
            const double expectedStep = scrollChars == WHEEL_PAGESCROLL
                ? double(std::max(16.0f, hScroll->bounds().width))
                : double(scrollChars) * 16.0;
            const double expectedOffset = std::min(expectedStep, hScroll->scroll_limit());
            POINT pt{40, 30};
            THROW_IF_WIN32_BOOL_FALSE(ClientToScreen(wheelWin.hwnd(), &pt));
            SendMessageW(wheelWin.hwnd(), WM_MOUSEWHEEL, MAKEWPARAM(MK_SHIFT, -WHEEL_DELTA), MAKELPARAM(pt.x, pt.y));
            require(std::abs(hScroll->scroll_offset() - expectedOffset) < 1e-3,
                "Shift+WM_MOUSEWHEEL did not scroll by SPI_GETWHEELSCROLLCHARS");

            // Restoring previous focus when an inactive scrolled window regains focus must not jump
            // the scroll view before a click lands on the element under the pointer.
            struct Clickable final : Element {
                explicit Clickable(int id, int& hit) : id(id), hit(hit) {
                    set_focusable(true);
                    set_preferred_size({160, 30});
                }
                int id;
                int& hit;
                bool pressed{};
                bool on_pointer(const PointerEvent& e) override {
                    if (e.kind == PointerEvent::Kind::down && e.button == PointerEvent::Button::left) {
                        pressed = capture_pointer();
                        return pressed;
                    }
                    if (e.kind == PointerEvent::Kind::up && e.button == PointerEvent::Button::left && pressed) {
                        pressed = false;
                        release_pointer();
                        if (bounds().width > 0 && e.position.x >= 0 && e.position.y >= 0 &&
                            e.position.x < bounds().width && e.position.y < bounds().height) {
                            hit = id;
                        }
                        return true;
                    }
                    return false;
                }
                void on_capture_lost() noexcept override { pressed = false; }
            };
            int clickedId = -1;
            auto sc = std::make_shared<Element>(ElementLayout{Kind::scroll});
            auto col = std::make_shared<Element>(ElementLayout{Kind::stack});
            std::vector<std::shared_ptr<Clickable>> rows;
            for (int i = 0; i < 40; ++i) {
                auto r = std::make_shared<Clickable>(i, clickedId);
                rows.push_back(r);
                col->add(r);
            }
            sc->add(col);
            ElementWindow clickWin{app, L"Inactive click", 160, 150, sc};
            clickWin.show(SW_SHOWNOACTIVATE);
            flush(clickWin);
            require(clickWin.focus_element(*rows[1]), "Focus row 1");
            sc->set_scroll_offset(600);
            flush(clickWin);
            SetFocus(nullptr);
            SetFocus(clickWin.hwnd());
            require(sc->scroll_offset() == 600, "Restoring previous focus on window activation jumped the scroll view");
            const auto clickPt = MAKELPARAM(static_cast<int>(std::lround(40 * clickWin.scale())),
                static_cast<int>(std::lround(75 * clickWin.scale())));
            SendMessageW(clickWin.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, clickPt);
            SendMessageW(clickWin.hwnd(), WM_LBUTTONUP, 0, clickPt);
            require(sc->scroll_offset() == 600 && clickedId == 22,
                "Clicking into a reactivated scrolled window jumped or missed the clicked row");
        }
    }
    app.close();
    return 0;
}

// A window destroyed while a hosted window inside it has the focus: as the tree is released the
// hosted window hides and hands the focus back to the window, which must not then walk elements
// that already left the tree (here the focusable one before it).
int hosted_teardown(const testing::Options& options) {
    testing::reset_keyboard();
    Application app{options.warp};
    {
        auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto before = std::make_shared<Tile>(0x203040);
        before->set_preferred_size({100, 20});
        before->set_focusable(true);
        root->add(before);
        auto window = std::make_unique<ElementWindow>(app, L"Hosted teardown", 200, 120, root);
        NativeControl edit{*window, L"EDIT", WS_TABSTOP | WS_VISIBLE | ES_AUTOHSCROLL};
        auto host = std::make_shared<HostedWindow>(edit.hwnd());
        host->set_preferred_size({120, 30});
        root->add(host);
        window->show(SW_SHOWNORMAL);
        flush(*window);
        // The focus goes to the control itself, as a click or UI Automation gives it, from the
        // element before it, which the window then remembers.
        require(window->focus_element(*before), "Focus the element before the hosted window");
        flush(*window);
        SetFocus(edit.hwnd());
        require(GetFocus() == edit.hwnd(), "The hosted window did not take the focus");
        // A press on an element that keeps out of the focus a press gives leaves it in the control.
        before->set_focus_on_press(false);
        const auto at = [&](float x, float y) {
            return MAKELPARAM(std::lround(x * window->scale()), std::lround(y * window->scale()));
        };
        SendMessageW(window->hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, at(5, 5));
        SendMessageW(window->hwnd(), WM_LBUTTONUP, 0, at(5, 5));
        require(GetFocus() == edit.hwnd() && !before->focused(), "A press took the focus from the hosted window");
        window.reset();
        require(!IsWindow(edit.hwnd()), "The hosted window outlived its window");
        require(!before->focused() && !host->focused(), "An element kept the focus of a destroyed window");

        // Tab leaving a HostedWindow whose layout hook removes the element and destroys its HWND must not UAF.
        // Allocate HostedWindow separately from the control block so weak_ptr does not keep its storage alive.
        {
            struct SelfRemovingRoot final : Element {
                SelfRemovingRoot() : Element(ElementLayout{Kind::stack}) { observe_layout(); }
                std::function<void()> act;
                void on_layout_updated() override { if (const auto once = std::exchange(act, {})) { once(); } }
            };
            auto root2 = std::make_shared<SelfRemovingRoot>();
            ElementWindow win2{app, L"Hosted Tab UAF", 200, 120, root2};
            NativeControl edit2{win2, L"EDIT", WS_TABSTOP | WS_VISIBLE | ES_AUTOHSCROLL};
            std::shared_ptr<HostedWindow> host2{new HostedWindow(edit2.hwnd())};
            host2->set_preferred_size({120, 30});
            root2->add(host2);
            std::weak_ptr<HostedWindow> weakHost = host2;
            win2.show(SW_SHOWNORMAL);
            flush(win2);
            require(win2.focus_element(*host2) && GetFocus() == edit2.hwnd(), "Focus single hosted window");
            auto* rawHost = host2.get();
            host2.reset();
            root2->act = [&] {
                root2->remove(*rawHost);
                THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(edit2.hwnd()));
            };
            root2->add(std::make_shared<Element>()); // Dirty layout so next_focus_from runs on_layout_updated.
            MSG message{};
            message.hwnd = edit2.hwnd();
            message.message = WM_KEYDOWN;
            message.wParam = VK_TAB;
            (void)SendMessageW(edit2.hwnd(), WM_GETDLGCODE, VK_TAB, reinterpret_cast<LPARAM>(&message));
            SendMessageW(edit2.hwnd(), WM_KEYDOWN, VK_TAB, 0);
            require(weakHost.expired() && !IsWindow(edit2.hwnd()), "Hosted window was not removed during Tab");
        }

        // Retiring the parent ElementWindow from a layout or focus callback during Tab out of a hosted
        // child must defer destruction until HostedWindow::leave() finishes, and still report errors.
        for (const int stage : {0, 1, 2}) {
            struct WatchedWindow final : ElementWindow {
                WatchedWindow(Application& a, std::shared_ptr<Element> r, bool& d)
                    : ElementWindow(a, L"Hosted Tab Retire Parent", 200, 120, std::move(r)), destroyed(d) {}
                ~WatchedWindow() override { destroyed = true; }
                bool& destroyed;
            };
            struct RetireRoot final : Element {
                RetireRoot() : Element(ElementLayout{Kind::stack}) { observe_layout(); }
                std::function<void()> act;
                void on_layout_updated() override { if (const auto once = std::exchange(act, {})) { once(); } }
            };
            struct RetireFocus final : Tile {
                using Tile::Tile;
                std::function<void()> onFocus;
                void on_focus_changed(bool gained) override {
                    if (gained) { if (const auto once = std::exchange(onFocus, {})) { once(); } }
                }
            };
            bool destroyed{}, aliveDuringCallback{}, dispatchingDuringCallback{};
            auto rootR = std::make_shared<RetireRoot>();
            auto nextR = std::make_shared<RetireFocus>(0x406080);
            nextR->set_preferred_size({100, 20});
            nextR->set_focusable(true);
            auto winR = std::make_unique<WatchedWindow>(app, rootR, destroyed);
            auto* rawWinR = winR.get();
            // Child edit is destroyed with its parent HWND; keep NativeControl scoped before retirement.
            const HWND editHwnd = CreateWindowExW(0, L"EDIT", nullptr, WS_CHILD | WS_TABSTOP | WS_VISIBLE | ES_AUTOHSCROLL,
                0, 0, 120, 30, rawWinR->hwnd(), nullptr, GetModuleHandleW(nullptr), nullptr);
            THROW_LAST_ERROR_IF_NULL(editHwnd);
            auto hostR = std::make_shared<HostedWindow>(editHwnd);
            hostR->set_preferred_size({120, 30});
            rootR->add(hostR);
            rootR->add(nextR);
            rawWinR->show(SW_SHOWNORMAL);
            flush(*rawWinR);
            require(rawWinR->focus_element(*hostR) && GetFocus() == editHwnd, "Focus hosted window before parent retire");
            auto retireParent = [&] {
                dispatchingDuringCallback = rawWinR->dispatching();
                app.retire(std::move(winR));
                aliveDuringCallback = !destroyed;
            };
            if (stage == 0) {
                rootR->act = retireParent;
                rootR->add(std::make_shared<Element>());
            } else {
                nextR->onFocus = [&, stage] {
                    retireParent();
                    if (stage == 2) { throw std::runtime_error("retired hosted tab error"); }
                };
            }
            MSG message{};
            message.hwnd = editHwnd;
            message.message = WM_KEYDOWN;
            message.wParam = VK_TAB;
            (void)SendMessageW(editHwnd, WM_GETDLGCODE, VK_TAB, reinterpret_cast<LPARAM>(&message));
            SendMessageW(editHwnd, WM_KEYDOWN, VK_TAB, 0);
            require(dispatchingDuringCallback && aliveDuringCallback && destroyed,
                "Parent window retired during hosted Tab was destroyed early or leaked");
            if (stage == 2) {
                PostQuitMessage(0);
                std::string caught;
                try { (void)app.run(); } catch (const std::runtime_error& error) { caught = error.what(); }
                require(caught == "retired hosted tab error",
                    "An exception thrown while retiring the parent during hosted Tab was lost");
                MSG quit{};
                (void)PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE);
            }
        }

        // An exception thrown while Tab leaves a HostedWindow must reach Application::run(), even if the
        // throwing focus handler detaches the HostedWindow first.
        for (const bool detachFirst : {false, true}) {
            struct ThrowingFocus final : Tile {
                using Tile::Tile;
                bool armed{};
                std::function<void()> beforeThrow;
                void on_focus_changed(bool gained) override {
                    if (!gained || !armed) { return; }
                    if (const auto once = std::exchange(beforeThrow, {})) { once(); }
                    throw std::runtime_error("hosted tab error");
                }
            };
            auto root3 = std::make_shared<Element>(ElementLayout{Kind::stack});
            auto next = std::make_shared<ThrowingFocus>(0x406080);
            next->set_preferred_size({100, 20});
            next->set_focusable(true);
            ElementWindow win3{app, L"Hosted Tab Error", 200, 120, root3};
            NativeControl edit3{win3, L"EDIT", WS_TABSTOP | WS_VISIBLE | ES_AUTOHSCROLL};
            auto host3 = std::make_shared<HostedWindow>(edit3.hwnd());
            host3->set_preferred_size({120, 30});
            root3->add(host3);
            root3->add(next);
            win3.show(SW_SHOWNORMAL);
            flush(win3);
            require(win3.focus_element(*host3) && GetFocus() == edit3.hwnd(), "Focus hosted window before throwing Tab");
            next->armed = true;
            if (detachFirst) {
                auto* rawRoot = root3.get();
                auto* rawHost = host3.get();
                host3.reset();
                next->beforeThrow = [rawRoot, rawHost] { rawRoot->remove(*rawHost); };
            }
            testing::reset_keyboard();
            MSG message{};
            message.hwnd = edit3.hwnd();
            message.message = WM_KEYDOWN;
            message.wParam = VK_TAB;
            (void)SendMessageW(edit3.hwnd(), WM_GETDLGCODE, VK_TAB, reinterpret_cast<LPARAM>(&message));
            SendMessageW(edit3.hwnd(), WM_KEYDOWN, VK_TAB, 0);
            PostMessageW(win3.hwnd(), WM_CLOSE, 0, 0);
            std::string caught;
            try { (void)app.run(); } catch (const std::runtime_error& error) { caught = error.what(); }
            require(caught == "hosted tab error", "An exception from Tab leaving a HostedWindow was lost");
            if (win3.hwnd()) { DestroyWindow(win3.hwnd()); }
        }
    }
    app.close();
    return 0;
}

// The focus cue: hidden at first, shown by a key press in the window or a window inside it, hidden
// by a press of a mouse button, and shared with the windows inside.
int focus_cues(const testing::Options& options) {
    testing::reset_keyboard();
    Application app{options.warp};
    {
        auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto first = std::make_shared<Tile>(0x203040);
        first->set_preferred_size({100, 20});
        first->set_focusable(true);
        root->add(first);
        ElementWindow window{app, L"Focus cues", 200, 120, root};
        NativeControl edit{window, L"EDIT", WS_TABSTOP | WS_VISIBLE | ES_AUTOHSCROLL};
        Button child{window, L"Child", [](ScopedSurfaceDraw&, numerics::float2, const Button::State&) {}};
        window.show(SW_SHOWNORMAL);
        flush(window);
        require(window.focus_element(*first), "Focus an element");
        require(!window.focus_visible() && !first->focus_visible(), "The focus showed before any key");
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_DOWN, 0);
        require(window.focus_visible() && first->focus_visible() && child.focus_visible(), "A key did not show the focus, here and inside");
        SendMessageW(window.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(150, 100));
        SendMessageW(window.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM(150, 100));
        require(!window.focus_visible() && !child.focus_visible(), "A click did not hide the focus");
        // A key in a window inside shows it for the whole window.
        SendMessageW(child.hwnd(), WM_KEYDOWN, VK_TAB, 0);
        require(window.focus_visible() && first->focus_visible(), "A key in a window inside did not show the focus");
    }
    app.close();
    return 0;
}

int tooltips(const testing::Options& options) {
    testing::reset_keyboard();
    Application app{options.warp};
    {
        auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto plain = std::make_shared<Tile>(0x203040);
        auto archive = std::make_shared<Tile>(0x406080);
        for (auto& tile : {plain, archive}) {
            tile->set_preferred_size({100, 30});
            tile->set_focusable(true);
            root->add(tile);
        }
        archive->set_tooltip(L"Archive (Backspace)");
        ElementWindow window{app, L"Tooltips", 200, 100, root};
        window.show(SW_SHOWNOACTIVATE);
        flush(window);

        // The tooltip window belongs to this thread; find the visible one and read its text.
        const auto shown_tip = [] {
            HWND found{};
            EnumThreadWindows(GetCurrentThreadId(), [](HWND hwnd, LPARAM out) {
                wchar_t name[64]{};
                GetClassNameW(hwnd, name, 64);
                if (std::wstring_view{name} == TOOLTIPS_CLASSW && IsWindowVisible(hwnd)) {
                    *reinterpret_cast<HWND*>(out) = hwnd;
                    return FALSE;
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(&found));
            return found;
        };
        const auto tip_text = [&](HWND tip) {
            wchar_t text[64]{};
            TOOLINFOW tool{};
            tool.cbSize = sizeof(tool);
            tool.hwnd = window.hwnd();
            tool.uId = reinterpret_cast<UINT_PTR>(window.hwnd());
            tool.lpszText = text;
            SendMessageW(tip, TTM_GETTEXTW, 64, reinterpret_cast<LPARAM>(&tool));
            return std::wstring{text};
        };
        // Runs messages, timers and the tooltip's fades included, until the condition holds or the
        // time passes. The pointer moves are synthetic and the real cursor is elsewhere, so the
        // WM_MOUSELEAVE that Windows posts for them is dropped.
        const auto pump_until = [&](auto&& condition, std::chrono::milliseconds limit) {
            const auto end = std::chrono::steady_clock::now() + limit;
            while (!condition() && std::chrono::steady_clock::now() < end) {
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
                MSG message{};
                while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                    if (message.message != WM_MOUSELEAVE) { DispatchMessageW(&message); }
                }
                window.rethrow_callback_error();
            }
            return condition();
        };
        const auto hidden = [&] { return !shown_tip(); };
        const auto delay = std::chrono::milliseconds{GetDoubleClickTime()};
        const auto at = [&](float x, float y) {
            return MAKELPARAM(static_cast<int>(x * window.scale()), static_cast<int>(y * window.scale()));
        };

        require(!window.tooltip_hwnd(), "A tooltip window existed before any tooltip showed");
        window.set_dark_tooltips(true);   // Kept for the tooltip window made later.
        SendMessageW(window.hwnd(), WM_MOUSEMOVE, 0, at(10, 10));
        require(!pump_until(shown_tip, delay * 2), "An element without a tooltip showed one");
        SendMessageW(window.hwnd(), WM_MOUSEMOVE, 0, at(10, 40));
        require(!shown_tip(), "The tooltip showed before the hover time");
        require(pump_until(shown_tip, delay * 4) && tip_text(shown_tip()) == L"Archive (Backspace)",
            "Resting on the element did not show its tooltip");
        require(window.tooltip_hwnd() == shown_tip(), "tooltip_hwnd() is not the tooltip shown");
        window.set_dark_tooltips(false);
        RECT r{};
        GetWindowRect(shown_tip(), &r);
        POINT below{0, static_cast<LONG>(40 * window.scale())};
        ClientToScreen(window.hwnd(), &below);
        require(r.top > below.y, "The tooltip covered the pointer");

        SendMessageW(window.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, at(10, 40));
        SendMessageW(window.hwnd(), WM_LBUTTONUP, 0, at(10, 40));
        require(pump_until(hidden, delay), "A press did not hide the tooltip");
        SendMessageW(window.hwnd(), WM_MOUSEMOVE, 0, at(12, 41));
        require(!pump_until(shown_tip, delay * 2), "The tooltip came back before the pointer left the element");

        SendMessageW(window.hwnd(), WM_MOUSEMOVE, 0, at(10, 80));
        require(window.focus_element(*plain), "Focus the first element");
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_TAB, 0);
        require(archive->focused() && pump_until(shown_tip, delay * 4), "Keyboard focus did not show the tooltip");
        GetWindowRect(shown_tip(), &r);
        POINT bottom{0, static_cast<LONG>(60 * window.scale())};
        ClientToScreen(window.hwnd(), &bottom);
        require(r.top >= bottom.y - 1, "The keyboard tooltip was not placed below the element");
        archive->set_tooltip(L"");
        require(pump_until(hidden, delay), "Clearing the text left the tooltip showing");

        // Tooltips near the monitor's bottom-right edge stay within the monitor work area on their
        // very first visible placement (without flashing off-screen before moving).
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        THROW_IF_WIN32_BOOL_FALSE(GetMonitorInfoW(MonitorFromWindow(window.hwnd(), MONITOR_DEFAULTTONEAREST), &monitor));
        const auto& work = monitor.rcWork;
        RECT winRect{};
        THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(window.hwnd(), &winRect));
        POINT archiveBottom{0, static_cast<LONG>(60 * window.scale())};
        ClientToScreen(window.hwnd(), &archiveBottom);
        const LONG winW = winRect.right - winRect.left;
        const LONG dy = (work.bottom - 2) - archiveBottom.y;
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(window.hwnd(), nullptr,
            work.right - winW, winRect.top + dy, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
        struct TipShowWatcher {
            HWND owner{};
            std::optional<RECT> firstShow{};
            static TipShowWatcher*& active() noexcept {
                static TipShowWatcher* current{};
                return current;
            }
            static LRESULT CALLBACK proc(int code, WPARAM wparam, LPARAM lparam) {
                auto* self = active();
                if (code == HC_ACTION && self && !self->firstShow) {
                    const auto& msg = *reinterpret_cast<const CWPSTRUCT*>(lparam);
                    if (msg.message == WM_WINDOWPOSCHANGED && GetWindow(msg.hwnd, GW_OWNER) == self->owner) {
                        wchar_t cls[64]{};
                        GetClassNameW(msg.hwnd, cls, 64);
                        const auto& wp = *reinterpret_cast<const WINDOWPOS*>(msg.lParam);
                        if (std::wstring_view{cls} == TOOLTIPS_CLASSW && (wp.flags & SWP_SHOWWINDOW) && wp.cx > 0 && wp.cy > 0) {
                            self->firstShow = RECT{wp.x, wp.y, wp.x + wp.cx, wp.y + wp.cy};
                        }
                    }
                }
                return CallNextHookEx(nullptr, code, wparam, lparam);
            }
        } watcher{window.hwnd(), std::nullopt};
        TipShowWatcher::active() = &watcher;
        const auto hook = SetWindowsHookExW(WH_CALLWNDPROC, &TipShowWatcher::proc, nullptr, GetCurrentThreadId());
        THROW_LAST_ERROR_IF_NULL(hook);
        const auto unhook = wil::scope_exit([&] {
            UnhookWindowsHookEx(hook);
            TipShowWatcher::active() = nullptr;
        });
        archive->set_tooltip(L"Archive this long message near the monitor edge (Backspace)");
        SendMessageW(window.hwnd(), WM_MOUSEMOVE, 0, at(10, 10));
        SendMessageW(window.hwnd(), WM_MOUSEMOVE, 0, at(190, 55));
        require(pump_until(shown_tip, delay * 4), "Edge pointer tooltip did not show");
        require(watcher.firstShow.has_value() && watcher.firstShow->left >= work.left &&
            watcher.firstShow->top >= work.top && watcher.firstShow->right <= work.right &&
            watcher.firstShow->bottom <= work.bottom,
            "Edge pointer tooltip first opened outside the monitor work area");
        GetWindowRect(shown_tip(), &r);
        require(r.left >= work.left && r.top >= work.top && r.right <= work.right && r.bottom <= work.bottom,
            "Pointer tooltip extended outside the monitor work area");
        SendMessageW(window.hwnd(), WM_MOUSEMOVE, 0, at(10, 10));
        require(pump_until(hidden, delay), "Leaving edge element did not hide tooltip");
        watcher.firstShow.reset();
        require(window.focus_element(*plain), "Focus plain before edge keyboard tooltip");
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_TAB, 0);
        require(archive->focused() && pump_until(shown_tip, delay * 4), "Edge keyboard tooltip did not show");
        require(watcher.firstShow.has_value() && watcher.firstShow->left >= work.left &&
            watcher.firstShow->top >= work.top && watcher.firstShow->right <= work.right &&
            watcher.firstShow->bottom <= work.bottom,
            "Edge keyboard tooltip first opened outside the monitor work area");
        GetWindowRect(shown_tip(), &r);
        POINT archiveTop{0, static_cast<LONG>(30 * window.scale())};
        ClientToScreen(window.hwnd(), &archiveTop);
        require(r.left >= work.left && r.top >= work.top && r.right <= work.right && r.bottom <= work.bottom &&
            r.bottom <= archiveTop.y + 1, "Keyboard tooltip extended outside the monitor work area");
        archive->set_tooltip(L"");
        require(pump_until(hidden, delay), "Clearing edge tooltip left it showing");

        // Removing and destroying a tooltip's element hides the shown tooltip without starting another
        // under an unmoved pointer.
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(window.hwnd(), nullptr, work.left + 40, work.top + 40, 0, 0,
            SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
        archive->set_tooltip(L"Underlying tip");
        auto transient = std::make_shared<Tile>(0x608040);
        transient->set_preferred_size({100, 30});
        transient->set_tooltip(L"Transient tip");
        root->insert(1, transient);
        flush(window);
        std::weak_ptr<Tile> transientRef = transient;
        SendMessageW(window.hwnd(), WM_MOUSEMOVE, 0, at(10, 40));
        require(pump_until(shown_tip, delay * 4) && tip_text(shown_tip()) == L"Transient tip",
            "Transient element did not show its tooltip");
        auto* rawTransient = transient.get();
        transient.reset();
        root->remove(*rawTransient);
        require(transientRef.expired(), "Transient tooltip element was kept alive");
        flush(window);
        require(pump_until(hidden, delay), "Destroying a tooltip's element left its tooltip showing");
        require(!pump_until(shown_tip, delay * 2),
            "Removing a destroyed tooltip's element started another tooltip under an unmoved pointer");
        archive->set_tooltip(L"");

        // Moving directly to a plain element before layout refresh also hides an expired tooltip via follow_tooltip.
        auto transient2 = std::make_shared<Tile>(0x608040);
        transient2->set_preferred_size({100, 30});
        transient2->set_tooltip(L"Transient tip 2");
        root->insert(1, transient2);
        flush(window);
        std::weak_ptr<Tile> transient2Ref = transient2;
        SendMessageW(window.hwnd(), WM_MOUSEMOVE, 0, at(10, 40));
        require(pump_until(shown_tip, delay * 4) && tip_text(shown_tip()) == L"Transient tip 2",
            "Second transient element did not show its tooltip");
        const HWND tip2 = shown_tip();
        auto* rawTransient2 = transient2.get();
        transient2.reset();
        root->remove(*rawTransient2);
        require(transient2Ref.expired(), "Second transient tooltip element was kept alive");
        SendMessageW(window.hwnd(), WM_MOUSEMOVE, 0, at(10, 10));
        // Pump only the tooltip HWND's own fade messages so window's queued update_message (refresh_tooltip) cannot run.
        const auto fadeEnd = std::chrono::steady_clock::now() + delay;
        while (IsWindowVisible(tip2) && std::chrono::steady_clock::now() < fadeEnd) {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
            MSG tipMsg{};
            while (PeekMessageW(&tipMsg, tip2, 0, 0, PM_REMOVE)) { DispatchMessageW(&tipMsg); }
        }
        require(!IsWindowVisible(tip2), "Moving to a plain element after destroying a tooltip's element left the tooltip showing");
        flush(window);

        // WM_CONTEXTMENU reaches the tree: a click by screen position, the keyboard by (-1, -1).
        std::vector<ContextMenuEvent> menus;
        archive->menu = [&](const ContextMenuEvent& e) { menus.push_back(e); return true; };
        POINT screen{static_cast<LONG>(10 * window.scale()), static_cast<LONG>(40 * window.scale())};
        ClientToScreen(window.hwnd(), &screen);
        require(SendMessageW(window.hwnd(), WM_CONTEXTMENU, reinterpret_cast<WPARAM>(window.hwnd()),
            MAKELPARAM(screen.x, screen.y)) == 0 && menus.size() == 1 && !menus[0].keyboard &&
            std::abs(menus[0].position.y - 10) < 1, "A right click's WM_CONTEXTMENU missed the element");
        SendMessageW(window.hwnd(), WM_CONTEXTMENU, reinterpret_cast<WPARAM>(window.hwnd()), static_cast<LPARAM>(-1));
        require(menus.size() == 2 && menus[1].keyboard, "Shift+F10's WM_CONTEXTMENU missed the focused element");
    }

    // Retiring the owner ElementWindow inside TTN_SHOW (raised synchronously during timer-driven
    // show_tooltip) must defer destruction until show_tooltip finishes without touching freed state.
    {
        struct RetiringTipWindow final : ElementWindow {
            RetiringTipWindow(Application& a, std::shared_ptr<Element> r, bool& d)
                : ElementWindow(a, L"Retiring tooltip", 200, 100, std::move(r)), destroyed(d) {}
            ~RetiringTipWindow() override { destroyed = true; }
            bool& destroyed;
            std::function<void()> onShow;
            std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override {
                if (message == WM_NOTIFY && tooltip_hwnd()) {
                    const auto* header = reinterpret_cast<const NMHDR*>(lparam);
                    if (header && header->hwndFrom == tooltip_hwnd() && header->code == TTN_SHOW) {
                        if (const auto once = std::exchange(onShow, {})) { once(); }
                    }
                }
                return ElementWindow::on_message(message, wparam, lparam);
            }
        };
        bool destroyed{}, sawShow{}, dispatchingDuringShow{}, aliveDuringShow{};
        auto tipRoot = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto tipTile = std::make_shared<Tile>(0x406080);
        tipTile->set_preferred_size({100, 40});
        tipTile->set_tooltip(L"Retire during TTN_SHOW");
        tipRoot->add(tipTile);
        auto retiring = std::make_unique<RetiringTipWindow>(app, tipRoot, destroyed);
        auto* raw = retiring.get();
        raw->onShow = [&] {
            sawShow = true;
            dispatchingDuringShow = raw->dispatching();
            app.retire(std::move(retiring));
            aliveDuringShow = !destroyed;
        };
        raw->show(SW_SHOWNOACTIVATE);
        flush(*raw);
        SendMessageW(raw->hwnd(), WM_MOUSEMOVE, 0,
            MAKELPARAM(static_cast<int>(10 * raw->scale()), static_cast<int>(10 * raw->scale())));
        const auto limit = std::chrono::steady_clock::now() + std::chrono::milliseconds{GetDoubleClickTime() * 4};
        while (!destroyed && std::chrono::steady_clock::now() < limit) {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
            MSG message{};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                if (message.message != WM_MOUSELEAVE) { DispatchMessageW(&message); }
            }
        }
        require(sawShow && dispatchingDuringShow && aliveDuringShow && destroyed,
            "Window retired during timer-driven TTN_SHOW was destroyed early or leaked");
    }
    app.close();
    return 0;
}
}

// A window that keeps out of the focus, as a popup that leaves it with its owner: presses reach
// its elements but focus neither the window nor them.
int focus_keeping(const testing::Options& options) {
    Application app{options.warp};
    {
        struct Keeper final : ElementWindow {
            using ElementWindow::ElementWindow;
            bool takes_focus() const noexcept override { return false; }
        };
        auto mainRoot = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto field = std::make_shared<Tile>(0x203040);
        field->set_preferred_size({100, 20});
        field->set_focusable(true);
        mainRoot->add(field);
        ElementWindow main{app, L"Owner", 200, 120, mainRoot};
        auto popupRoot = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto choice = std::make_shared<Tile>(0x406080);
        choice->set_preferred_size({100, 20});
        choice->set_focusable(true);
        popupRoot->add(choice);
        Window::Options options;
        options.style = WS_POPUP;
        options.extendedStyle = WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
        options.owner = main.hwnd();
        Keeper popup{app, L"Choices", 120, 60, popupRoot, options};
        main.show(SW_SHOWNORMAL);
        popup.show(SW_SHOWNOACTIVATE);
        flush(main);
        flush(popup);
        require(main.focus_element(*field), "The owner did not take the focus");
        const auto at = [&](float x, float y) {
            return MAKELPARAM(static_cast<int>(x * popup.scale()), static_cast<int>(y * popup.scale()));
        };
        SendMessageW(popup.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, at(10, 10));
        SendMessageW(popup.hwnd(), WM_LBUTTONUP, 0, at(10, 10));
        require(choice->lastPress.x == 10 && !choice->focused() && !popup.elements().focused(), "A press focused an element of the popup");
        require(GetFocus() == main.hwnd() && field->focused(), "A press in the popup took the owner's focus");
        require(!popup.focus_element(*choice) && !choice->focused(), "focus_element focused a window that keeps out of the focus");
    }
    app.close();
    return 0;
}

// What a window that is activated again does with its focus. Without a key, a window that was left with
// nothing focused must not give the next Space to its first button.
int focus_returning(const testing::Options& options) {
    testing::reset_keyboard();
    Application app{options.warp};
    {
        auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto first = std::make_shared<Tile>(0x203040), second = std::make_shared<Tile>(0x406080);
        for (const auto& tile : {first, second}) {
            tile->set_preferred_size({100, 20});
            tile->set_focusable(true);
            root->add(tile);
        }
        ElementWindow window{app, L"Focus that returns", 200, 120, root};
        Window other{app, L"Another window", 120, 80};
        other.show(SW_SHOWNOACTIVATE);
        const auto leave_and_return = [&] {
            other.focus();
            require(!window.focused() && !window.elements().focused(), "A window without the focus kept a focused element");
            window.focus();
            require(window.focused(), "The window did not get the focus back");
        };
        window.show(SW_SHOWNORMAL);
        flush(window);
        require(window.focused() && first->focused(), "A new window did not focus its first element");
        window.focus_element(*second);
        leave_and_return();
        require(second->focused(), "The focused element did not get the focus back");

        window.elements().focus(nullptr);
        leave_and_return();
        require(!window.elements().focused(), "A window left with nothing focused came back with a focused element");
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_SPACE, 0);
        require(!first->lastKey && !second->lastKey, "A key reached an element without the focus");
        leave_and_return();
        require(!window.elements().focused(), "Only the first return kept the focus empty");
        // Tab still finds a tab stop. It can also be down when Alt+Tab returns to the window, which asks for none.
        const auto with_tab_down = [&](const auto& act) {
            BYTE keys[256]{};
            THROW_IF_WIN32_BOOL_FALSE(GetKeyboardState(keys));
            keys[VK_TAB] = 0x80;
            THROW_IF_WIN32_BOOL_FALSE(SetKeyboardState(keys));
            act();
            testing::reset_keyboard();
        };
        with_tab_down(leave_and_return);
        require(!window.elements().focused(), "Alt+Tab to the window focused an element");
        window.focus_element(*second);
        with_tab_down(leave_and_return);
        require(second->focused(), "Alt+Tab to the window moved the focus");
        window.elements().focus(nullptr);
        leave_and_return();
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_TAB, 0);
        require(first->focused(), "Tab after an empty return found no element");

        window.elements().focus(nullptr);
        window.show(SW_MINIMIZE);
        window.show(SW_RESTORE);
        window.focus();
        require(window.focused() && !window.elements().focused(), "A minimized window came back with a focused element");

        // Shown again it starts over, also the way a popup is shown.
        require(window.focus_element(*second), "Focus the second element");
        window.show(SW_HIDE);
        window.show(SW_SHOWNORMAL);
        window.focus();
        require(second->focused(), "A window shown again forgot its focused element");
        for (const bool popup : {false, true}) {
            window.elements().focus(nullptr);
            window.show(SW_HIDE);
            if (!popup) { window.show(SW_SHOWNORMAL); }
            else {
                THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(window.hwnd(), nullptr, 0, 0, 0, 0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_SHOWWINDOW));
            }
            window.focus();
            require(first->focused(), "A window shown again did not start with its first element");
        }

        // Also one that is hidden in the background.
        window.elements().focus(nullptr);
        other.focus();
        window.show(SW_HIDE);
        window.show(SW_SHOWNOACTIVATE);
        window.focus();
        require(first->focused(), "A window hidden in the background did not start over");

        // A dialog disables its owner first, which takes the focus away as well.
        ElementWindow pane{app, L"Pane", 100, 40, [] {
            auto content = std::make_shared<Element>(ElementLayout{Kind::stack});
            for (int i = 0; i < 2; ++i) {
                content->add(std::make_shared<Tile>(0x608040));
                content->children().back()->set_preferred_size({50, 20});
                content->children().back()->set_focusable(true);
            }
            return content;
        }(), window.hwnd()};
        flush(pane);
        auto& choice = *pane.elements().root().children().back();
        for (auto* owner : {&window, &pane}) {
            auto& item = owner == &window ? static_cast<Element&>(*second) : choice;
            require(owner->focus_element(item), "Focus the element that opens a dialog");
            window.set_enabled(false);
            require(!owner->elements().focused(), "A disabled window kept a focused element");
            other.focus();
            window.set_enabled(true);
            SetActiveWindow(window.hwnd());
            require(owner->focused() && item.focused(), "The focus did not return after a dialog");
        }
        // A pane that was hidden with its window starts over as well, although it stayed visible itself.
        pane.elements().focus(nullptr);
        window.show(SW_HIDE);
        other.focus();
        window.show(SW_SHOWNORMAL);
        SetActiveWindow(window.hwnd());
        require(pane.focused() && pane.elements().root().children().front()->focused(), "A pane shown again did not start with its first element");
        pane.elements().focus(nullptr);
        other.focus();
        window.show(SW_HIDE);
        window.show(SW_SHOWNOACTIVATE);
        pane.focus();
        require(pane.elements().root().children().front()->focused(), "A pane hidden in the background did not start over");
        {
            // A page between the window and the pane, as of tabs.
            Window page{app, L"Page", 120, 60, window.hwnd()};
            auto content = std::make_shared<Tile>(0x608040);
            content->set_focusable(true);
            ElementWindow inside{app, L"Pane on a page", 100, 40, content, page.hwnd()};
            flush(inside);
            require(inside.focus_element(*content), "Focus an element on the page");
            inside.elements().focus(nullptr);
            other.focus();
            page.show(SW_HIDE);
            page.show(SW_SHOWNOACTIVATE);
            inside.focus();
            require(content->focused(), "A pane on a page that was hidden did not start over");
        }

        // Tab from a window inside asks for a tab stop.
        window.focus_element(*second);
        SetFocus(pane.hwnd());
        with_tab_down([&] { SetFocus(window.hwnd()); });
        require(first->focused(), "Tab into the window did not start with its first element");

        // What had the focus cannot take it back. The window does not choose another in its place, but
        // Tab goes on from there.
        const auto third = std::make_shared<Tile>(0x608040);
        third->set_preferred_size({100, 20});
        third->set_focusable(true);
        root->add(third);
        for (const bool gone : {false, true}) {
            require(window.focus_element(*second), "Focus the element that cannot take the focus back");
            other.focus();
            if (gone) { root->remove(*second); } else { second->set_enabled(false); }
            window.focus();
            require(window.focused() && !window.elements().focused(), "The window replaced an element that cannot take the focus back");
            SendMessageW(window.hwnd(), WM_KEYDOWN, VK_TAB, 0);
            require(third->focused(), "Tab did not go on from an element that was lost in the background");
            second->set_enabled(true);
        }

        // The place where the focus was lost outlasts a visit to another window, unless Tab comes from there.
        root->insert(1, second);
        const auto lose = [&] {
            second->set_enabled(true);
            require(window.focus_element(*second), "Focus the element that is disabled next");
            second->set_enabled(false);
        };
        lose();
        leave_and_return();
        SendMessageW(window.hwnd(), WM_KEYDOWN, VK_TAB, 0);
        require(third->focused(), "Another window made Tab start over");
        lose();
        SetFocus(pane.hwnd());
        with_tab_down([&] { SetFocus(window.hwnd()); });
        require(first->focused(), "Tab from a window inside did not enter at the first element");
        window.rethrow_callback_error();
    }
    app.close();
    return 0;
}

// SetMenu and GetMenuItemCount also succeed when a composition-only HWND has nowhere to paint
// its native menu. Check the actual label pixels in the frame.
bool menu_labels_visible(HWND hwnd) {
    RECT frame{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(hwnd, &frame));
    const wil::unique_hdc_window screen{GetDC(nullptr)};
    const wil::unique_hdc memory{CreateCompatibleDC(screen.get())};
    const wil::unique_hbitmap bitmap{CreateCompatibleBitmap(screen.get(), frame.right - frame.left, frame.bottom - frame.top)};
    require(memory && bitmap, "Could not allocate the frame capture");
    const auto selected = wil::SelectObject(memory.get(), bitmap.get());
    THROW_IF_WIN32_BOOL_FALSE(PrintWindow(hwnd, memory.get(), PW_RENDERFULLCONTENT));
    const auto menu = GetMenu(hwnd);
    for (UINT item = 0; item < static_cast<UINT>(GetMenuItemCount(menu)); ++item) {
        RECT bounds{};
        THROW_IF_WIN32_BOOL_FALSE(GetMenuItemRect(hwnd, menu, item, &bounds));
        OffsetRect(&bounds, -frame.left, -frame.top);
        InflateRect(&bounds, -2, -2);
        const auto background = GetPixel(memory.get(), bounds.left, bounds.top);
        require(background != CLR_INVALID, "A menu item is outside the frame");
        unsigned ink{};
        for (LONG y = bounds.top; y < bounds.bottom; ++y) {
            for (LONG x = bounds.left; x < bounds.right; ++x) {
                const auto pixel = GetPixel(memory.get(), x, y);
                if (pixel != CLR_INVALID && pixel != background) { ++ink; }
            }
        }
        if (ink < 8) { return false; }
    }
    return true;
}

int native_menu(const testing::Options& options) {
    Application app{options.warp};
    {
        ElementWindow window{app, L"Native menu", 420, 240, Window::Content::native, std::make_shared<Element>()};
        wil::unique_hmenu menu{CreateMenu()};
        for (const auto* name : {L"&File", L"&Edit", L"&View"}) {
            wil::unique_hmenu popup{CreatePopupMenu()};
            THROW_IF_WIN32_BOOL_FALSE(AppendMenuW(popup.get(), MF_STRING, 1, L"Command"));
            THROW_IF_WIN32_BOOL_FALSE(AppendMenuW(menu.get(), MF_POPUP, reinterpret_cast<UINT_PTR>(popup.get()), name));
            popup.release();
        }
        THROW_IF_WIN32_BOOL_FALSE(SetMenu(window.hwnd(), menu.get()));
        menu.release();
        window.elements().set_background(0x202124);
        window.show(SW_SHOWNOACTIVATE);
        UpdateWindow(window.hwnd());
        // The non-client frame is composed after ShowWindow. Pump queued paints while waiting.
        const auto deadline = GetTickCount64() + 3000;
        bool visible{};
        do {
            MSG message{};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) { DispatchMessageW(&message); }
            app.commit();
            visible = menu_labels_visible(window.hwnd());
            if (!visible) { MsgWaitForMultipleObjectsEx(0, nullptr, 16, QS_ALLINPUT, MWMO_INPUTAVAILABLE); }
        } while (!visible && GetTickCount64() < deadline);
        window.rethrow_callback_error();
        require(visible, "The native menu labels did not paint");
    }
    app.close();
    return 0;
}

// Shortcuts on plain keys get what the focused element, an editor or a native window leaves, also
// with nothing focused, and a key that one consumes types nothing.
int unhandled_keys(const testing::Options& options) {
    testing::reset_keyboard();
    Application app{options.warp};
    struct Field final : Element {   // Uses Space, and shows what is typed.
        Field() { set_focusable(true); set_preferred_size({0, 20}); }
        std::wstring typed;
        std::function<void(const KeyEvent&)> pressed;
        bool on_key(const KeyEvent& e) override {
            if (pressed && e.down) { pressed(e); }
            return e.key == VK_SPACE;
        }
        bool on_text_input(std::wstring_view text) override { typed += text; return true; }
    };
    struct Dialog final : ElementWindow {
        using ElementWindow::ElementWindow;
        unsigned cancels{};
        std::function<void()> cued;
        void on_focus_visible(bool visible) override {
            ElementWindow::on_focus_visible(visible);
            if (visible && cued) { cued(); }
        }
        std::optional<LRESULT> on_message(UINT message, WPARAM wparam, LPARAM lparam) override {
            if (message == WM_COMMAND && LOWORD(wparam) == IDCANCEL) { ++cancels; }
            return ElementWindow::on_message(message, wparam, lparam);
        }
    };
    {
        auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto field = std::make_shared<Field>(), inside = std::make_shared<Field>();
        auto editor = std::make_shared<TextBox>(TextBox::Options{.name = L"Editor"});
        root->add(field);
        root->add(editor);
        Dialog window{app, L"Unhandled keys", 300, 200, root};
        ElementWindow pane{app, L"Pane", 100, 40, inside, window.hwnd()};
        NativeControl native{window, L"EDIT", WS_VISIBLE | WS_TABSTOP};
        window.show(SW_SHOWNORMAL);
        std::vector<unsigned> seen;
        unsigned commands{}, consumed{'M'};
        auto shortcuts = window.on_key_unhandled([&](const KeyEvent& e) {
            require(e.down, "A key release came as a key press");
            // A menu that the handler runs would take a character that waits, and a dead key is already
            // with the next one.
            MSG typed{};
            require(!PeekMessageW(&typed, window.hwnd(), WM_CHAR, WM_DEADCHAR, PM_NOREMOVE) || typed.message == WM_QUIT ||
                typed.lParam != e.keyData, "A key had typed before its shortcut ran");
            seen.push_back(e.key);
            return e.key == consumed;
        });
        const auto press = [&](HWND target, std::initializer_list<unsigned> keys) {
            seen.clear();
            for (const auto key : keys) {
                const auto scan = static_cast<LPARAM>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC)) << 16;
                THROW_IF_WIN32_BOOL_FALSE(PostMessageW(target, WM_KEYDOWN, key, 1 | scan));
                THROW_IF_WIN32_BOOL_FALSE(PostMessageW(target, WM_KEYUP, key, 1 | scan | (3LL << 30)));
            }
            // Windows gives this one once nothing else is queued.
            PostQuitMessage(0);
            require(app.run() == 0, "Message loop");
            return seen;
        };
        using Keys = std::vector<unsigned>;
        window.focus();
        window.elements().focus(nullptr);
        require(press(window.hwnd(), {VK_SPACE, VK_DOWN, VK_RETURN, VK_ESCAPE, 'M', VK_F5}) ==
            Keys{VK_SPACE, VK_DOWN, VK_RETURN, VK_ESCAPE, 'M', VK_F5}, "With nothing focused, keys did not reach the shortcuts");
        window.elements().focus(field.get());
        require(press(window.hwnd(), {VK_SPACE, 'M', 'X', VK_DOWN}) == Keys{'M', 'X', VK_DOWN},
            "The shortcuts did not get just the keys that the focused element left");
        require(field->typed == L" x", "A consumed key typed, or another did not");
        require(press(window.hwnd(), {VK_CANCEL}) == Keys{VK_CANCEL}, "Ctrl+Break did not reach the shortcuts");
        window.elements().focus(editor.get());
        require(press(window.hwnd(), {'M', 'X', VK_F5}) == Keys{VK_F5} && editor->text() == L"mx", "A shortcut took a key from the editor");
        require(press(window.hwnd(), {VK_BACK}).empty() && editor->text() == L"m", "Backspace did not reach the editor");
        editor->set_read_only(true);
        require(press(window.hwnd(), {'M'}) == Keys{'M'}, "A read-only editor kept a key it does not use");
        // A preview comes first, and a pane inside the window before the window.
        {
            auto preview = window.on_key_preview([](const KeyEvent& e) { return e.key == 'P'; });
            Keys inner;
            auto ofPane = pane.on_key_unhandled([&](const KeyEvent& e) {
                inner.push_back(e.key);
                return e.key == 'I';
            });
            pane.focus();
            require(press(pane.hwnd(), {'P', 'I', 'O'}) == Keys{'O'} && inner == Keys{'I', 'O'},
                "The keys of a pane did not reach its own shortcuts and then those of its window");
        }
        SetFocus(native.hwnd());
        THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), WM_KEYDOWN, 'M', 1));
        require(press(native.hwnd(), {'M'}) == Keys{'M'}, "A shortcut took a key from a native control");
        wchar_t text[8]{};
        GetWindowTextW(native.hwnd(), text, 8);
        require(std::wstring_view{text} == L"m", "A shortcut took a character from a native control");
        // A key held down on a windowed button is still its own.
        composia::Button button{window, L"Hold"};
        button.focus();
        seen.clear();
        SendMessageW(button.hwnd(), WM_KEYDOWN, VK_SPACE, 1);
        SendMessageW(button.hwnd(), WM_KEYDOWN, VK_SPACE, 2 | (1 << 30));
        SendMessageW(button.hwnd(), WM_KEYDOWN, VK_F5, 1);
        require(seen == Keys{VK_F5}, "A shortcut took a key that a button holds");
        // Without a handler the dialog manager has these keys again.
        window.focus();
        window.elements().focus(nullptr);
        const auto wants = [&](WPARAM key) { return SendMessageW(window.hwnd(), WM_GETDLGCODE, key, 0); };
        require(wants(VK_RETURN) == DLGC_WANTMESSAGE && wants(VK_DOWN) == DLGC_WANTARROWS && !(wants(VK_TAB) & DLGC_WANTARROWS) &&
            !wants(0) && !wants('M'), "The window did not ask for just the keys that the dialog manager would keep");
        shortcuts.disconnect();
        require(!wants(VK_RETURN) && !wants(VK_DOWN) && press(window.hwnd(), {'M'}).empty(), "A disconnected shortcut still had the keys");
        // One that is connected during a key press starts with the next, whatever connects it.
        {
            std::optional<Connection> connected;
            unsigned offered{};
            const auto connect = [&](Window& to) {
                if (!connected) { connected.emplace(to.on_key_unhandled([&](const KeyEvent&) { ++offered; return true; })); }
            };
            const auto starts_next = [&](Window& target, Field& typing) {
                typing.typed.clear();
                press(target.hwnd(), {'A'});
                press(target.hwnd(), {'B'});
                connected.reset();
                return std::exchange(offered, 0) == 1 && typing.typed == L"a";
            };
            window.elements().focus(field.get());
            field->pressed = [&](const KeyEvent&) { connect(window); };
            require(starts_next(window, *field), "A shortcut got the key press during which the focused element connected it");
            field->pressed = {};
            // The first key after a press of the mouse shows the focus.
            THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), WM_MBUTTONDOWN, MK_MBUTTON, 0));
            THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), WM_MBUTTONUP, 0, 0));
            press(window.hwnd(), {});
            require(!window.focus_visible(), "The mouse did not hide the focus");
            window.elements().focus(field.get());
            window.cued = [&] { connect(window); };
            require(starts_next(window, *field), "A shortcut got the key press during which the focus became visible");
            window.cued = {};
            {
                auto preview = window.on_key_preview([&](const KeyEvent&) { connect(window); return false; });
                require(starts_next(window, *field), "A shortcut got the key press during which a preview connected it");
                // The dialog manager had this key when it was pressed.
                window.elements().focus(nullptr);
                press(window.hwnd(), {VK_ESCAPE});
                require(window.cancels == 1 && !offered, "Escape did not cancel while a shortcut was being connected");
                press(window.hwnd(), {VK_ESCAPE});
                require(window.cancels == 1 && std::exchange(offered, 0) == 1, "Escape did not reach a shortcut that was there");
                connected.reset();
            }
            auto around = window.on_key_unhandled([](const KeyEvent&) { return false; });
            pane.focus();
            pane.elements().focus(inside.get());
            inside->pressed = [&](const KeyEvent&) { connect(pane); };
            require(starts_next(pane, *inside), "A shortcut of a pane got the key press during which it was connected");
            inside->pressed = {};
            window.focus();
        }
        // A shortcut can end the message loop.
        {
            auto quitting = window.on_key_unhandled([](const KeyEvent&) { PostQuitMessage(5); return true; });
            THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), WM_KEYDOWN, 'E', 1));
            require(app.run() == 5, "A shortcut could not end the message loop");
        }
        // A shortcut can close the window.
        auto closing = window.on_key_unhandled([&](const KeyEvent&) {
            ++commands;
            THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd()));
            return true;
        });
        THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), WM_KEYDOWN, 'Q', 1));
        require(app.run() == 0 && commands == 1 && !window.hwnd(), "A shortcut could not close its window");
    }
    // IME association follows focus: disabled for non-text elements, read-only/password TextBox,
    // and unfocused windows; enabled for editable TextBox and elements opting in via accepts_ime().
    {
        const auto has_ime = [](HWND hwnd) {
            if (const HIMC context = ImmGetContext(hwnd)) {
                ImmReleaseContext(hwnd, context);
                return true;
            }
            return false;
        };
        struct CustomEditor final : Element {
            CustomEditor() { set_focusable(true); set_preferred_size({80, 24}); }
            bool ime{true};
            void set_ime(bool value) { ime = value; update_ime(); }
            bool accepts_ime() const noexcept override { return ime; }
        };
        auto root = std::make_shared<Element>(ElementLayout{Kind::stack});
        auto plain = std::make_shared<Field>();
        auto editor = std::make_shared<TextBox>(TextBox::Options{.name = L"Editable"});
        auto secret = std::make_shared<TextBox>(TextBox::Options{.name = L"Secret", .passwordChar = L'*'});
        auto custom = std::make_shared<CustomEditor>();
        root->add(plain);
        root->add(editor);
        root->add(secret);
        root->add(custom);
        ElementWindow imeWindow{app, L"IME state", 240, 180, root};
        NativeControl childEdit{imeWindow, L"EDIT", WS_CHILD | WS_VISIBLE | WS_TABSTOP};
        auto hosted = std::make_shared<HostedWindow>(childEdit.hwnd());
        hosted->set_preferred_size({80, 24});
        root->add(hosted);
        imeWindow.show(SW_SHOWNORMAL);
        flush(imeWindow);

        require(!has_ime(imeWindow.hwnd()), "ElementWindow started with IME enabled while nothing was focused");
        require(imeWindow.focus_element(*plain) && !has_ime(imeWindow.hwnd()),
            "IME stayed enabled when a non-text element took focus");
        require(imeWindow.focus_element(*editor) && has_ime(imeWindow.hwnd()),
            "IME was not enabled when an editable TextBox took focus");
        editor->set_read_only(true);
        require(!has_ime(imeWindow.hwnd()), "Switching a focused TextBox to read-only left IME enabled");
        editor->set_read_only(false);
        require(has_ime(imeWindow.hwnd()), "Switching a focused TextBox back to editable did not re-enable IME");
        require(imeWindow.focus_element(*secret) && !has_ime(imeWindow.hwnd()),
            "IME stayed enabled on a password TextBox");
        require(imeWindow.focus_element(*custom) && has_ime(imeWindow.hwnd()),
            "IME was not enabled for an element overriding accepts_ime()");
        custom->set_ime(false);
        require(!has_ime(imeWindow.hwnd()), "update_ime() did not disable IME on a focused custom element");
        custom->set_ime(true);
        require(has_ime(imeWindow.hwnd()), "update_ime() did not re-enable IME on a focused custom element");
        require(imeWindow.focus_element(*hosted) && !has_ime(imeWindow.hwnd()) && has_ime(childEdit.hwnd()),
            "Focusing a HostedWindow EDIT broke the child HWND's own IME context or left the host IME active");
        require(imeWindow.focus_element(*editor) && has_ime(imeWindow.hwnd()), "Refocus editor before window blur");
        SetFocus(nullptr);
        require(!imeWindow.focused() && !has_ime(imeWindow.hwnd()), "Losing window focus left IME enabled");
        imeWindow.focus();
        require(editor->focused() && has_ime(imeWindow.hwnd()), "Restoring focus to TextBox did not restore IME");

        // Retiring the window or removing a sole-owned editor synchronously inside WM_IME_SETCONTEXT
        // during focus change, removal, or TextBox/Element setters must keep both the window and the
        // editor alive until the operation finishes.
        struct RetireOnImeWindow final : ElementWindow {
            RetireOnImeWindow(Application& a, std::shared_ptr<Element> r, bool& d)
                : ElementWindow(a, L"Retire IME", 200, 120, std::move(r)), destroyed(d) {}
            ~RetireOnImeWindow() override { destroyed = true; }
            std::function<void()> onImeSetContext;
            bool& destroyed;
            std::optional<LRESULT> on_message(UINT msg, WPARAM w, LPARAM l) override {
                if (msg == WM_IME_SETCONTEXT && onImeSetContext) {
                    if (auto once = std::exchange(onImeSetContext, {})) { once(); }
                }
                return ElementWindow::on_message(msg, w, l);
            }
        };
        struct AvailImeBox final : Element {
            AvailImeBox() { set_focusable(true); set_preferred_size({80, 24}); }
            bool accepts_ime() const noexcept override { return true; }
            void set_avail(bool v) { set_available(v); }
        };
        enum class ImeTrigger { focusOther, removeEditor, readOnly, disable, unavailable, collapse, unfocusable };
        for (const auto trigger : {ImeTrigger::focusOther, ImeTrigger::removeEditor, ImeTrigger::readOnly,
                                   ImeTrigger::disable, ImeTrigger::unavailable, ImeTrigger::collapse, ImeTrigger::unfocusable}) {
            for (const bool directRemove : {false, true}) {
                if (directRemove && trigger == ImeTrigger::removeEditor) { continue; }
                bool destroyed{}, dispatchingDuring{}, aliveDuring{}, editorAliveDuring{};
                auto r = std::make_shared<Element>(ElementLayout{Kind::stack});
                std::shared_ptr<Element> ed;
                TextBox* rawTextBox{};
                AvailImeBox* rawAvailBox{};
                if (trigger == ImeTrigger::unavailable) {
                    auto box = std::make_shared<AvailImeBox>();
                    rawAvailBox = box.get();
                    ed = std::move(box);
                } else {
                    std::shared_ptr<TextBox> box{new TextBox(TextBox::Options{.name = L"Box"})};
                    rawTextBox = box.get();
                    ed = std::move(box);
                }
                auto* rawEd = ed.get();
                std::weak_ptr<Element> weakEd = ed;
                auto btn = std::make_shared<Field>();
                r->add(std::move(ed));
                r->add(btn);
                auto win = std::make_unique<RetireOnImeWindow>(app, r, destroyed);
                auto* raw = win.get();
                const auto cleanup = raw->on_destroy([&] {
                    if (const auto live = weakEd.lock(); live && live->parent() == r.get()) { r->remove(*live); }
                });
                raw->show(SW_SHOWNORMAL);
                flush(*raw);
                require(raw->focus_element(*rawEd) && has_ime(raw->hwnd()), "Seed sole-owned IME-active editor");
                raw->onImeSetContext = [&] {
                    dispatchingDuring = raw->dispatching();
                    if (directRemove) {
                        if (const auto live = weakEd.lock(); live && live->parent() == r.get()) { r->remove(*live); }
                        editorAliveDuring = !weakEd.expired();
                    } else {
                        app.retire(std::move(win));
                        aliveDuring = !destroyed;
                        editorAliveDuring = !weakEd.expired();
                    }
                };
                switch (trigger) {
                case ImeTrigger::focusOther: (void)raw->elements().focus(btn.get()); break;
                case ImeTrigger::removeEditor: r->remove(*rawEd); break;
                case ImeTrigger::readOnly: rawTextBox->set_read_only(true); break;
                case ImeTrigger::disable: rawEd->set_enabled(false); break;
                case ImeTrigger::unavailable: rawAvailBox->set_avail(false); break;
                case ImeTrigger::collapse: rawEd->set_collapsed(true); break;
                case ImeTrigger::unfocusable: rawEd->set_focusable(false); break;
                }
                if (directRemove) {
                    require(dispatchingDuring && editorAliveDuring && weakEd.expired(),
                        "Removing a sole-owned editor during WM_IME_SETCONTEXT destroyed it before the setter returned");
                } else {
                    require(dispatchingDuring && aliveDuring && editorAliveDuring && destroyed && weakEd.expired(),
                        "Retiring the window during WM_IME_SETCONTEXT freed it or its sole-owned editor early, or leaked it");
                }
            }
        }

        // Disabling a parent window propagates to child panes outside their own window_proc;
        // retiring a child pane inside its focus-loss or WM_IME_SETCONTEXT callback must keep
        // the pane alive until ElementWindow::on_enabled() finishes.
        struct RetirePane final : ElementWindow {
            RetirePane(Application& a, std::shared_ptr<Element> r, HWND parent, bool& d)
                : ElementWindow(a, L"Retire pane", 160, 80, std::move(r), parent), destroyed(d) {}
            ~RetirePane() override { destroyed = true; }
            std::function<void()> onImeSetContext;
            bool& destroyed;
            std::optional<LRESULT> on_message(UINT msg, WPARAM w, LPARAM l) override {
                if (msg == WM_IME_SETCONTEXT && onImeSetContext) {
                    if (auto once = std::exchange(onImeSetContext, {})) { once(); }
                }
                return ElementWindow::on_message(msg, w, l);
            }
        };
        struct FocusLossBox final : Element {
            FocusLossBox() { set_focusable(true); set_preferred_size({80, 24}); }
            std::function<void()> onBlur;
            bool accepts_ime() const noexcept override { return true; }
            void on_focus_changed(bool gained) override {
                if (!gained && onBlur) { if (auto once = std::exchange(onBlur, {})) { once(); } }
            }
        };
        for (const bool viaBlur : {false, true}) {
            bool paneDestroyed{}, paneDispatching{}, paneAlive{};
            ElementWindow parent(app, L"Disable parent", 220, 140, std::make_shared<Element>());
            parent.show(SW_SHOWNORMAL);
            auto paneRoot = std::make_shared<Element>(ElementLayout{Kind::stack});
            std::shared_ptr<Element> focusedEl;
            std::shared_ptr<FocusLossBox> blurBox;
            if (viaBlur) {
                blurBox = std::make_shared<FocusLossBox>();
                focusedEl = blurBox;
            } else {
                focusedEl = std::shared_ptr<TextBox>{new TextBox(TextBox::Options{.name = L"PaneBox"})};
            }
            paneRoot->add(focusedEl);
            auto pane = std::make_unique<RetirePane>(app, paneRoot, parent.hwnd(), paneDestroyed);
            auto* rawPane = pane.get();
            rawPane->set_bounds({10, 10, 160, 80});
            flush(parent);
            flush(*rawPane);
            require(rawPane->focus_element(*focusedEl) && has_ime(rawPane->hwnd()),
                "Child pane editor did not take focus and enable IME");
            auto retireNow = [&] {
                paneDispatching = rawPane->dispatching();
                app.retire(std::move(pane));
                paneAlive = !paneDestroyed;
            };
            if (viaBlur) { blurBox->onBlur = retireNow; }
            else { rawPane->onImeSetContext = retireNow; }
            parent.set_enabled(false);
            require(paneDispatching && paneAlive && paneDestroyed,
                "Disabling a parent freed a retiring child pane before on_enabled() finished");
        }
    }
    app.close();
    return 0;
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {{"pixels", pixels}, {"lifetime", lifetime}, {"navigation", navigation}, {"hosted", hosted}, {"focus-keeping", focus_keeping},
        {"focus-returning", focus_returning}, {"unhandled-keys", unhandled_keys},
        {"tooltips", tooltips}, {"visuals", visuals}, {"snapshot", snapshot}, {"hosted-teardown", hosted_teardown},
        {"focus-cues", focus_cues}, {"layout-draws", layout_draws}, {"layout-closes", layout_closes}, {"native-menu", native_menu}});
}
