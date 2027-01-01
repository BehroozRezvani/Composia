# Composia guide

See the [UI headers](../include/composia) and [control headers](../controls/include/composia)
for API contracts, the [examples](../examples) for complete applications and the
[shared-pane guide](resizing.md) for coordinated resizing and native text fields.

- [The application and its thread](#the-application-and-its-thread)
- [Windows](#windows)
- [Drawing](#drawing)
- [Content inside one window](#content-inside-one-window)
- [Lookless controls](#lookless-controls)
- [Lists and trees](#lists-and-trees)
- [Accessibility](#accessibility)
- [Text input and native controls](#text-input-and-native-controls)
- [System appearance](#system-appearance)
- [Button](#button)
- [GPU content](#gpu-content)
- [Virtual surfaces](#virtual-surfaces)
- [Screen capture](#screen-capture)
- [Graphics device loss](#graphics-device-loss)
- [Errors](#errors)
- [Diagnostics](#diagnostics)

## The application and its thread

Create one `Application` on the UI thread before any window, and pass it to each
`Window`. It joins the thread to a single-threaded apartment and creates the dispatcher
queue, the compositor, and the graphics device. The thread must not already be in a
multithreaded apartment. Everything else in Composia belongs on this thread, except
`Application::post`, which queues work from any thread; `Application` and `Window`
operations called from another thread throw `std::logic_error`.

`Application::run()` runs the message loop for every window. It returns when the last
top-level window is destroyed, or with the exit code of a `WM_QUIT`. It routes keyboard
messages through the dialog manager, so Tab and Shift+Tab move between child windows
that are tab stops, as in a dialog. It also watches for graphics device removal and,
after an automatic software fallback, DXGI adapter changes while idle (see
[Graphics device loss](#graphics-device-loss)), and rethrows the first
exception that escaped a window's message handler or a posted callback.

### When to commit

The message loop commits Composition changes after dispatch. Reuse transient windows
when possible. Creating and destroying many before their first commit can accumulate
[pending work](../benchmarks/README.md#window-lifetime-and-input). To submit changes
before returning from a callback, use `app.update(window, layout)`. The outermost
update paints pending changes and commits them. Keep the window alive throughout.
The display may present the frame later.

### Shutdown order

To shut down, destroy the window objects and any Composition objects you hold, then call
`app.close()`. It drops posted callbacks that have not run, drains the dispatcher queue
while the graphics device still exists, releases the compositor and the device, and
rethrows a callback error not yet reported. The destructor closes an application that
was not closed, but can only log errors. The application must outlive its windows and
any thread that calls `post`. A thread can create another `Application` after one has
been destroyed.

### DPI awareness

Embed a manifest that declares PerMonitorV2 DPI awareness, such as
`resources/composia.manifest` (`COMPOSIA_MANIFEST` in CMake). Layout uses DIPs,
surfaces use physical pixels, and each window's visual tree applies the DPI scale.

## Windows

To release a window from a message handler, call `app.retire(std::move(window))`
with its owning `unique_ptr`. If `Window::dispatching()` is true, destruction waits
for nested messages and paint cleanup to finish. Otherwise it happens immediately.
Hide the window first if necessary. Calling `app.close()` during that dispatch
throws `std::logic_error`.

### Create a window

`Window` owns an HWND: a top-level window, or a child when given a parent HWND. Child
windows are tab stops. Derive from it and override the hooks you need: `on_paint`,
`on_resize` (which also runs after a DPI change), `on_hover`, `on_focus`,
`on_capture_lost`, `on_enabled`, `on_graphics_recreated`, `on_appearance_changed`, and
`on_message` for any raw message. `on_message` runs first; returning a result stops further
processing.

Resizable top-level composition windows, including ordinary `ElementWindow` instances,
[prepare the new size automatically](resizing.md#keep-the-content-with-the-edge-of-the-window).
In `on_resize` and painting, read `client_bounds()` or `client_pixels()`. The HWND can still
have its previous size. Use `WM_WINDOWPOSCHANGED` for the new screen position.

`Window::Options` gives a window its styles, extended styles and owner at creation, which a
dialog or a popup needs: Windows takes an owner and `WS_EX_NOREDIRECTIONBITMAP` only then, and
changing styles later redraws the frame. `center_on(owner)` places a dialog over its owner
(centering on the owner's monitor work area if the owner is minimized, and recentering once
when moving across monitors changes DPI), and
a `ModalScope` disables the owner for as long as the dialog is open, as a modal dialog does,
without a nested message loop. `set_minimum_size` keeps the client area at least as large as the
content needs, in DIPs, when the user sizes the window. For example,
`window.set_minimum_size({480, 320})` reserves room for the client area on the
next resize. Pass `{}` to restore the system minimum. If you return a result for
`WM_GETMINMAXINFO` in `on_message`, your handler decides the minimum instead.

### Pointer, focus and enabled state

The window tracks the state every control needs, before `on_message` sees the message,
so an override can handle a raw message and still read the state:

- **Hover.** `hovered()` and `on_hover` report whether the pointer is over the client
  area. While the window has captured the pointer, Windows keeps sending moves from
  outside and reports no leave until the capture ends, so hover follows the pointer
  position then.
- **Capture.** `capture_pointer()` and `release_pointer()`, with `on_capture_lost` when
  another window takes the capture or `WM_CANCELMODE` cancels it, never for an explicit
  release. Destroying the window releases its capture.
- **Focus.** `focus()`, `focused()`, and `on_focus`. When a top-level window is activated
  again (after Alt+Tab, another window, or minimize and restore), it gives the focus back
  to the window inside it that last had it, as dialogs do, as long as that window is
  still visible and enabled. A multiline edit control that hands Tab on with
  `WM_NEXTDLGCTL` gets the same handling as in a dialog.
- **Enabled state.** `set_enabled()` and `enabled()`, where `enabled()` is false while any
  ancestor is disabled. Windows sends `WM_ENABLE` only to the window whose own state
  changed, so the window refreshes every Composia window below it, and `on_enabled`
  reports each change of the effective state. A disabled top-level window, such as the
  owner of a modal dialog, therefore disables its Composia controls too.
- **DIPs.** `pointer_position()` converts a client-relative mouse message to DIPs,
  `pointer_position_from_screen()` does the same for wheel messages, `scale()` is the DPI
  factor, `client_bounds()` is the client area in DIPs, and `set_bounds()` places a
  window in DIPs, rounding each edge to whole pixels.

Code that does not derive from the window, such as a parent watching a `Button`,
subscribes to the same changes with `on_hover_changed`, `on_focus_changed`,
`on_enabled_changed`, `on_pointer_capture_lost`, and `on_destroy`. Each signal fires after
the window's hook, and each returns a `Connection`: the callback runs for as long as the
connection lives.

### Keyboard accelerators

Keyboard accelerators go through `on_key_preview`. `Application::run` offers each key
press (`WM_KEYDOWN` and `WM_SYSKEYDOWN`) to the previews of the window it is aimed at and of
every window that contains it, innermost first, before the dialog manager, the focused
control or a retained tree sees it. A handler that returns true consumes the key, so it
produces no character and Tab or Enter do nothing else:

```cpp
auto shortcuts = window.on_key_preview([&](const composia::KeyEvent& key) {
    if (key.control && !key.shift && !key.alt && key.key == 'N') { new_message(); return true; }
    return false;
});
```

### Shortcuts on unhandled keys

For a shortcut on a plain key, let the focused control try it first. For example,
Space should activate a focused button or insert a space in an editor before a
media player considers pausing. Connect `on_key_unhandled` to handle keys left
over after input routing, including when no element has focus. The innermost
window gets the first chance. Under `Application::run`, returning true also
suppresses the corresponding character.

```cpp
auto playback = window.on_key_unhandled([&](const composia::KeyEvent& key) {
    if (key.key != VK_SPACE || key.control || key.alt) { return false; }
    toggle_playback();
    return true;
});
```

Editors keep typing keys. Open dropdowns and menus keep unmodified typing and
navigation keys but leave function and media keys available. A list keeps Up and
Down even at its ends. A `ScrollView` lets the key through when it cannot scroll
any farther. Native controls and the dialog manager keep their keys, including
Tab traversal. With an unhandled-key subscription and no focused element, Enter
and Escape reach the handler instead of becoming `IDOK` and `IDCANCEL`.

### After destruction

After the native window is destroyed, by `DestroyWindow`, with its parent, or by the
`Window` destructor, `hwnd()` is null, `dpi()` is zero, and operations that need the
window throw `HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE)`.

### Extending content into the title bar

Use `Window::Frame::extended` for a search box or other commands beside the
Windows minimize, maximize and close buttons. Windows draws those buttons and
handles their input, including Snap Layouts on Windows 11. The application draws
the rest of the title bar. The title passed to the constructor still names the
window for the taskbar and accessibility. Choose a frame or an explicit
`Options::style`. An extended frame supplies its own DWM margin and ignores
`Options::shadow`.

If you override `Window::on_message`, leave `WM_NCPAINT` to Composia. Windows
needs to process it to keep the caption buttons responsive.

Give `ElementWindow` a dedicated title bar at the top of the client area. Put
your own layout inside it. In this example `search` is an ordinary focusable
element, such as a `TextBox`, and `body` holds the rest of the window.

```cpp
using namespace composia;
auto root = std::make_shared<Element>(ElementLayout{.kind = ElementLayout::Kind::flex});
auto bar = std::make_shared<Element>();
auto row = std::make_shared<Element>(ElementLayout{
    .kind = ElementLayout::Kind::stack, .axis = layout::Axis::horizontal,
    .gap = 12, .padding = {12, 4, 12, 4}, .crossAlign = layout::Align::center});
auto title = std::make_shared<Text>(L"Library");
row->set_hit_testable(false);
title->set_hit_testable(false);
row->add(title);
search->set_preferred_size({220, 32});
row->add(search);
bar->add(row);
root->add(bar);
body->set_flex_grow(1);
root->add(body);

Window::Options options;
options.frame = Window::Frame::extended;
ElementWindow window{app, L"Library", 720, 480, root, options};
window.set_title_bar(bar);
window.show();
```

The bar itself drags the window. The row and title let hits through to the bar,
while the search box takes input as it does in the body. Leave some space to
drag at the narrowest supported width. Composia manages the bar's overlay
layout, padding, preferred size and shrink setting. The tree owns the bar.
Calling `set_title_bar({})` clears the designation and restores the default
drag region. It leaves the old element and its layout in place.

For custom drawing, `Window::title_bar_metrics()` gives the minimum height
and padding in client DIPs. Read them on resize. Leave the padding clear for
the system buttons and resize edges, including the strip above the work area
when maximized. `CompositionWindowTarget::render` keeps the button area
transparent even when the canvas background is opaque. Keep other visuals,
child windows and any fill behind the canvas out of that area. Use
`set_dark_title_bar` to match the native buttons to a dark app.

With no designated bar, empty space in the top strip drags by default. For
custom regions, `set_frame_hit_test` can return `HTCLIENT` over app controls,
`HTSYSMENU` over an app icon and `HTCAPTION` over drag regions. The system
buttons and resize edges always take precedence. For full screen remove
`WS_OVERLAPPEDWINDOW` from the saved style and use `SWP_FRAMECHANGED`. The
metrics become zero while `WS_CAPTION` is absent. Collapse your own bar too
if you want to hide its content. Restore the style and apply the frame change
again to bring the buttons back.

### Borderless windows

An `ElementWindow` starts with a transparent canvas. Give it a borderless frame to
draw the whole window, including its title bar. The size is still in DIPs.

```cpp
composia::Window::Options options;
options.frame = composia::Window::Frame::resizable_borderless;
options.corners = composia::Window::Corners::round;
composia::ElementWindow window{app, L"Player", 640, 360, root, options};
window.set_frame_hit_test([](composia::layout::Point p) {
    return p.y < 36 ? HTCAPTION : HTCLIENT;
});
window.show();
```

`Frame::borderless` gives a fixed window without sizing edges. Both frames are
for top-level windows and take the place of `Options::style`. An owner and extended
styles still apply. A plain `Window` needs `Content::composition` and its own
composition target for a transparent canvas. A borderless frame alone paints nothing.

A part left clear shows the desktop or the window underneath. A brush with alpha
paints a translucent part. Use `window.elements().set_background(rgb)` for an opaque
base, or `std::nullopt` to clear it again. Draw borders and title text like any
other content and animate a decoration with a hosted visual.

The frame hit test receives client DIPs. Windows moves the window from `HTCAPTION`.
A resizable frame keeps the system menu, double-click to maximize, sizing commands
and Snap. Its edges and corners take precedence at the current DPI, except when
maximized or without `WS_THICKFRAME`, which an application can take away for full
screen. Leave room inside those edges for controls.

For a title bar with controls, give just its empty space to Windows. Here `bar`
is the background element and `maximize` is a retained button inside it.

```cpp
window.set_frame_hit_test([&](composia::layout::Point p) {
    auto* hit = window.elements().hit_test(p);
    if (hit == maximize.get() && maximize->enabled()) { return HTMAXBUTTON; }
    return hit == bar.get() ? HTCAPTION : HTCLIENT;
});
```

`HTMAXBUTTON` lets Windows 11 offer Snap Layouts. Composia passes the mouse
messages on to the button. Use ordinary named buttons for the keyboard and UI
Automation too. Have the maximize button call
`window.show(IsZoomed(window.hwnd()) ? SW_RESTORE : SW_MAXIMIZE)` and the minimize
button call `window.show(SW_MINIMIZE)`. Post `WM_CLOSE` to the window for Close,
so the application can ask about unsaved work. Keep the objects used by the hit
test alive or remove the test with `set_frame_hit_test({})`.

Transparency alone still takes input. To leave holes that clicks pass through to
other applications, call `set_shape` with the rectangles to keep. Windows clips
both drawing and input to their union. This floating toolbar has a gap of 16 DIPs
between its two parts.

```cpp
window.set_shape(std::array{composia::layout::Rect{0, 0, 120, 48},
                            composia::layout::Rect{136, 0, 120, 48}});
```

The window keeps the rectangles in client DIPs and follows changes of DPI. Set
them again when the layout changes their positions. `set_shape({})` restores the
rectangle of the whole window. For an arbitrary Win32 region use `SetWindowRgn`
directly instead. No pixel readback is involved.

### Corners, shadows and backdrops

`Window::Options` leaves the outline and corners to Windows by default, even
with a custom title bar. Set `border` to `Window::Border::none` to hide the
outline without changing the resize edges. Use `Window::Border::system` for
the system outline. `PopupWindow::Options` accepts the same border choices.

Set `corners` to `Window::Corners::round`, `round_small`, `square` or `system`.
Set `shadow` to true to request a shadow. Windows can keep shaped, snapped
or maximized windows square.

On Windows 11 build 22621 or later, request a backdrop behind the whole composition
window. Leave the canvas clear where the material should show. A window with a native
backing bitmap returns false because the bitmap would cover the material.
`set_dark_title_bar` also sets the light or dark appearance of the material.
For a long-lived window
use Mica. For a transient one use `Backdrop::acrylic`. Here the window uses an
opaque background under high contrast or when the request fails.

```cpp
const auto& appearance = app.appearance();
if (appearance.highContrast || !window.set_backdrop(composia::Window::Backdrop::mica)) {
    window.elements().set_background(appearance.colors.window);
}
```

A successful request lets Windows choose the rendering under the user's settings.
`Backdrop::none` removes the material. Revisit the background in
`on_appearance_changed` if the window follows system settings.

## Drawing

`CompositionWindowTarget` puts Composition content in a window: a visual tree rooted at
`root()`, scaled for the window's DPI so that its children are laid out in DIPs, with a
canvas sprite at the bottom that shows a drawing surface the size of the client area.
Add your own visuals above the canvas through `root().Children()`.
The canvas uses a virtual drawing surface so a partial repaint in one window
keeps its pixels while another window resizes. A change in client pixel size
replaces the surface. Keep the brush or call `surface()` again after a resize.
Use `logical_size()` for the client size in DIPs. During a synchronized drag
the root visual can size itself relative to the window, leaving `root().Size()`
at zero. See [frame timing](resizing.md#frame-timing).

`render(window, painter)` paints the canvas in one call. It sizes the surface to the
client area at the window's DPI, opens a drawing scope through `Application::render`
(which retries once after device loss), and passes the scope and the client size in
DIPs to the painter. It skips minimized and empty windows.

### Partial repaints

`invalidate()` schedules a repaint of the whole client area and
`invalidate(layout::Rect)` of a DIP rectangle, rounded out to whole pixels. Requests
coalesce. A normal repaint runs through `WM_PAINT`. A synchronized resize can
call `on_paint` directly before the HWND changes size. In both cases
`paint_rect()` reports the client pixels being repainted. Once the surface holds a complete frame, `render` called from
`on_paint` updates only that area: Composition keeps the rest of the surface, the scope
clips drawing to the area, and `ScopedSurfaceDraw::update_bounds()` reports it so a
painter can skip anything outside. A painter that always draws the whole scene stays
correct. A resize, a DPI change, a replaced graphics device or an uncommitted
`VirtualSurface` update can require a full repaint.

### Drawing scope

`ScopedSurfaceDraw` is one balanced `BeginDraw`/`EndDraw` on any Composition drawing
surface. Its Direct2D context draws in DIPs from the surface's top-left corner, with the
surface's atlas offset already applied. Given an update rectangle in surface pixels, it
updates only that rectangle and clips drawing to it. `solid_brush(color)` hands out
brushes owned by the scope, created once per color, so nothing device-dependent outlives
the frame. Call `finish()` to see `EndDraw` failures; the destructor ends an unfinished
scope during exception unwinding. Do not nest scopes on one graphics device or call the
context's own `BeginDraw` or `EndDraw`.

### Measure and draw text

`TextLayout` keeps a DirectWrite layout across frames, with a font family, weight, and
locale; `resize` sets the box it wraps in, and `metrics()` measures it. It needs only the
DirectWrite factory, so it survives device replacement.

### Animations and timers

`AnimationHelpers.hpp` has shortcuts for building a visual tree: `container` and `sprite`
visuals, `implicit_offset` (later offset changes animate), and `center_in_parent`
(an expression that keeps a visual centered as sizes change). Composition runs every
animation on its own, so no animation needs a timer. For a wait, such as a delay before saving or
a tooltip's pause, `Timer` (`Timer.hpp`) runs a callback on the UI thread from the dispatcher
queue: never after `stop()` or its destruction, with its errors rethrown by `run()` as a posted
callback's are, and without the `WM_TIMER` a window procedure would have to tell apart from its own.

## Content inside one window

Combine retained elements on one composition surface. Use an `ElementWindow`
to handle layout, painting, input and accessibility for the tree.

### Labels, images and panels

For labels, use `Text` from `<composia/Text.hpp>`. It measures its content, keeps a
DirectWrite layout across paints and exposes the full text to UI Automation. Its
preferred size sets a minimum before parent constraints. Set the final font size
and color again with `set_style` when the application's appearance changes.
The default style uses a single line with an ellipsis. Set `wrap` for a
multiline label or `ellipsis = false` to turn off trimming.

```cpp
auto label = std::make_shared<composia::Text>(L"Ready", composia::Text::Style{
    .fontSize = 14 * app.appearance().textScale,
    .foreground = app.appearance().colors.windowText, .wrap = true});
panel->add(label);
label->set_text(L"Changes saved");
```

`Image` from `<composia/Image.hpp>` takes one premultiplied `0xAARRGGBB`
value per pixel, starting with the top row. For
example, `std::make_shared<composia::Image>(w, h, std::move(pixels), L"Map", 192)`
uses a natural size of half the pixel dimensions in DIPs. Give it a description
unless it is decorative. The image uploads again when the drawing device changes.
The application chooses where to load and decode the data. By default
`Image::Stretch::uniform` fits the whole image into its slot. Call
`set_stretch` with `uniformToFill` to crop around the center, `fill` to
stretch each axis independently or `none` to keep the natural size.

Use `Panel` from `<composia/Panel.hpp>` for a background, separator or custom
drawing behind children. Call `invalidate()` when data captured by the painter
changes. Replacing the callback with `set_painter` invalidates the panel for you.

```cpp
auto surface = std::make_shared<composia::Panel>(
    [](composia::ScopedSurfaceDraw& draw, composia::layout::Size size) {
        draw.context()->FillRectangle({0, 0, size.width, size.height}, draw.solid_brush(0x202020));
    }, composia::ElementLayout{composia::ElementLayout::Kind::stack});
```

### Hosting a retained tree

`ElementWindow` hosts a tree in a top-level window or a child pane. It sizes the root
to the client area, forwards mouse and keyboard input, and schedules partial paints.
Pass a parent HWND to place a pane in the tab order beside native controls.
A subclass whose `takes_focus` returns false keeps out of the keyboard focus, as a popup that
leaves it with its owner: presses reach its elements but focus neither the window nor them.
Call `request_frame()` to present pending tree damage and reposition hosted
visuals together. Repeated requests share one dispatcher update.

### Expanding damage for effects

When an effect samples neighbouring pixels, repaint the entire effect and its
source area together. This example covers a button sampling eight DIPs beyond
its edges.

```cpp
window.set_damage_expander([button](composia::layout::Rect r) {
    auto [x, y, w, h] = button->viewport_bounds();
    if (r.x >= x + w + 8 || r.y >= y + h + 8 || r.x + r.width <= x - 8 || r.y + r.height <= y - 8)
        return r;
    return composia::layout::Rect{x - 8, y - 8, w + 16, h + 16};
});
```

For multiple effects, include the dependencies of any other effects reached by
the enlarged rectangle. Composia does not call the expander again on its result.

The callback runs after layout for partial paint requests. The window keeps
the original area, rounds out to pixels and clips to the client. Return the
input unchanged to leave an update alone. Pass `{}` to remove the callback.

### Popup windows

`PopupWindow` is an `ElementWindow` owned by a top-level window. Menus and
suggestions can extend beyond the owner's edges. Pass screen pixels for points
and rectangles, and DIPs for the popup size. Windows uses the target monitor's DPI.
Use `show_at` for a pointer position or `show_below` for a rectangle or element.
The popup can flip or shrink to stay in the monitor's work area.

| Placement for `show_below` | Effect |
| --- | --- |
| `Below::leading` (default) | Start at the anchor's left edge. |
| `Below::match_width` | Match the width of the anchor. |
| `Below::trailing_inside_owner` | Align the right edges and stay inside the owner. |
| `Below::leading_or_beside` | Try the side if the full height cannot fit above or below. |

Use `popup.show_below(window, *button, {240, 180})` for a retained button.
This overload uses its visible area and returns false if none is visible.
For other uses, `window.screen_bounds(*button, true)` gives the clipped
rectangle in screen pixels. Omit `true` for the full bounds. Both use the last
layout, so call `window.elements().update_layout()` after changing the tree.

To position a specific point inside the popup over its trigger, call
`popup.show_aligned(anchor, size, y)` with the screen rectangle in pixels and
size and vertical offset in DIPs, or `popup.show_aligned(window, *button, size, y)`
for a retained element (which matches press hit-testing at fractional DPI and
returns false if none of the element is visible). The popup centers horizontally and aligns
that offset with the anchor's vertical center where space allows.
Use `Options::background` for the fill and `set_dark` for a dark frame.
After a successful `set_backdrop`, `set_background(rgb, opacity)` can tint
the material. Leave the background opaque when a backdrop is unavailable.

With `Activation::take_focus` (the default) the popup takes the keyboard, as a menu does, while
its owner's title bar stays active; when it closes it gives the activation back. With
`keep_owner_focus` it never activates and stays above its owner, as a dropdown's list does while
the field keeps the keyboard and forwards keys to it. It closes on Escape, `WM_CANCELMODE`,
losing the activation (to anything but a popup it owns), its owner being minimized or destroyed,
and with the popup that owns it; `on_closed` reports why, once per showing.

With `Options::lightDismiss`, an outside press or wheel event dismisses the popup.
The target receives the press first. With `Options::consumeAnchorPress`, the popup
consumes a press on its anchor to prevent immediate reopening. Otherwise the anchor
can check `closed_by_anchor_press`. Wheel events over the popup go to it even when
Windows sends them to the focus window.

Moving, deactivating or disabling the owner, or entering a modal state, also closes
the popup. Thread hooks run only while the popup is open and defer closing until
after the message. `Options::menu` raises UI Automation's MenuOpened and MenuClosed.

Reuse the popup across showings. `on_closed` can run inside a popup handler.
Use `Application::retire` if you must release it there. Post any modal dialog
to open after the handler returns.

### Native menu bars

For a window with a native Win32 menu bar, pass `Window::Content::native` before
the root element. Windows can then paint the menu into the window's backing bitmap
while Composia renders the document into a standalone Composition target.

```cpp
composia::ElementWindow window{app, L"Notes", 720, 480,
    composia::Window::Content::native, root};
SetMenu(window.hwnd(), menu);
```

### A row of swatches

For custom content, derive from `Element` and draw in local DIPs. These
three swatches divide the available width and show keyboard focus.

```cpp
#include <composia/ElementWindow.hpp>
#include <composia/ScopedSurfaceDraw.hpp>

class Swatch : public composia::Element {
public:
    explicit Swatch(unsigned rgb) : rgb_(rgb) {
        set_preferred_size({64, 32});
        set_focusable(true);
    }
private:
    void paint(composia::ScopedSurfaceDraw& draw) override {
        const D2D1_RECT_F box{0, 0, bounds().width, bounds().height};
        draw.context()->FillRectangle(box, draw.solid_brush(rgb_));
        if (focus_visible()) { draw.context()->DrawRectangle(box, draw.solid_brush(0xffffff), 2); }
    }
    unsigned rgb_;
};

// Inside an application, keep the window alive through app.run().
using namespace composia;
auto row = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::flex, layout::Axis::horizontal, 8});
for (unsigned rgb : {0x005a9eu, 0x28754eu, 0x884477u}) {
    auto swatch = std::make_shared<Swatch>(rgb);
    swatch->set_flex_grow(1);
    row->add(swatch);
}
ElementWindow window{app, L"Swatches", 320, 80, row};
window.show();
```

### Layout containers

`ElementTree` retains custom-drawn elements on one surface. Each parent owns its
children through `shared_ptr`. Remove a child before adding it elsewhere. Work with the
tree on the UI thread. Override `measure_content` for intrinsic sizing such as wrapped
text, `paint` for drawing in local DIPs, `paint_over` for drawing above the children, and
`on_pointer` or `on_key` for input. `claims_pointer` lets an element take pointer input
at a point before its children there, as a scrollbar over content does. An
unbounded measurement axis is positive infinity. Return finite, nonnegative dimensions.

For gestures, subtract successive `PointerEvent::timeMs` values as unsigned
milliseconds. `ElementWindow` supplies the Windows message time, so a slow
paint between two moves does not change their recorded interval. Synthetic
events can supply their own times. Equal times give no velocity sample.
Inside `on_pointer`, `pointer_moved()` reports whether a move changed viewport
position from the prior pointer event, letting controls ignore synthetic moves
at a resting cursor, and `pointer_superseded()` reports whether a nested pointer
dispatch or leave superseded the event's hover state (such as a captured release
interrupted by a nested move).

| Container | Placement |
| --- | --- |
| Overlay (default) | Each child fills the parent. Higher z indices paint later. Ties follow insertion order. |
| Canvas | The canvas supplies its intrinsic extent. Children keep their measured size and use their offsets as coordinates. |
| Stack | Children take their measured length and, by default, stretch across the other axis. Overflowing lengths shorten at the far edge. |
| Flex | A single row or column. Extra space follows each child's flex-grow weight. A deficit shrinks children in proportion to their measured lengths. Children stretch across the axis by default. |
| Grid | Equal-width columns in insertion order. Each row takes the height of its tallest child. The gap applies in both directions. |
| Scroll | One child measured without a limit on the scrolling axis. The viewport clips its content and clamps the offset. Nest scroll containers for two axes. |

### Context menus and tooltips

A right click, Shift+F10 or the menu key reaches the tree as `on_context_menu`. It starts at
the element under the pointer, or at the focused element for the keyboard, and bubbles like
other input until a handler returns true. The position is local to each recipient: the
pointer, or for the keyboard the lower-left corner of the focused element's visible part.
An unhandled request goes on to the parent window, as `DefWindowProc` sends it. Custom
hosts call `ElementTree::context_menu`.

`set_tooltip` gives an element a tooltip, which its `ElementWindow` shows in a native tooltip
window: below the pointer once it rests on the element, or on a descendant without a
tooltip of its own, for the system's hover time, and below the element when keyboard focus
reaches it. A press, a key, the wheel, or the pointer leaving hides it, and it shows again
only after the pointer or focus moves on. The text is also the element's UI Automation help
text when its accessibility description has none, so icon-only controls are described.
Use `window.set_dark_tooltips(true)` for a dark native tooltip. The setting
applies even before the first tooltip creates its HWND.

### Collapsing content and reserving space

Use `findBar->set_collapsed(true)` to hide a subtree without removing it. Its slot,
gap and Tab stops disappear. Collapse clears focus and capture, and hides the subtree
from UI Automation navigation. A provider held across a collapse can still navigate
to its parent, but cannot reach children or siblings until the subtree reopens.
`collapsed()` reports the element's own flag. Showing
a parent leaves independently collapsed children hidden. Code can still set what is
inside, such as the choice in a radio group or a list, before showing it. Use
`set_clip` instead to keep the reserved space.

In a custom element, `on_enabled_changed` observes changes to the element's
own flag. Check `enabled()` before handling user actions because an ancestor
can also disable or collapse the subtree. Use `enabled_when_shown()` for a
programmatic choice that can be prepared while the subtree is collapsed.

In a flex row with a long label and a button, `button->set_flex_shrink(false)` lets
the label shrink first. If reserved items alone exceed the available length, they
shrink proportionally. The default remains proportional shrinking of all children.

### Alignment, scrolling and padding

Stack and flex containers align their children. `crossAlign` places them across the axis:
`stretch` (the default) fills it, while `start`, `center` and `end` keep each child at its
measured breadth there, at most the container's. `set_align` on a child overrides its
parent's `crossAlign` for that child, as a button that keeps its own width in a column does.
`mainAlign` places the children as a group along the axis when they leave room and no flex
weight takes it: at the `start` (the default), in the `center`, or at the `end`. Changing
alignment arranges the children again without measuring them again, though a child kept
narrower than the container lays out its own children at that breadth.

The wheel scrolls the nearest enabled scroll container on its axis under the pointer that
can still move (passing through disabled descendants), by the lines Windows is set to scroll
per detent (16 DIPs a line), or by the viewport's length when it is set to scroll a page.
Holding Shift (without Ctrl) turns the vertical wheel into horizontal scrolling, so it
scrolls horizontal containers instead of vertical ones.

Every container insets its children by its `padding` (`layout::Insets`, or `Insets::all(n)`
for the same space on each edge). The padding adds to the container's intrinsic size, so a
padded element without children is as large as its padding, and a scroll viewport scrolls its
content inside it.

### Hit testing and input

`set_offset` translates a whole subtree after layout. Every ancestor clips both drawing
and hit-testing. An element takes the pointer in its whole area, also where it paints
nothing. Call `set_hit_testable(false)` on a container that only arranges content over
other elements, so that the pointer reaches them wherever its children are not.

Hover follows the pointer, and after each layout the tree finds the element
under the pointer's resting place again, so content that appears, goes or moves under a still
pointer, as when rows are replaced or a view scrolls, is hovered without the pointer moving. Pointer and key events bubble up the original path until a handler
returns true. Pointer positions are relative to each recipient.

Input handlers can remove their own elements and control actions can destroy the
control. Keep the tree alive throughout dispatch. Use `Application::retire` to
release a window handling a message. A posted callback or timer can run inside a
nested modal loop, even while the window is disabled. See [callback lifetime](architecture.md#callback-lifetime).

### Layout callbacks

`measure_content`, `arrange` and `paint` must leave tree properties and
structure alone. An element that calls `observe_layout()` hears of its own layout in
`on_layout_updated`, once its bounds are final. Moving an ancestor can leave the element's
own layout unchanged. To place a window over a pane, observe the container that moves the
pane. The hook may change the layout (another pass
follows, up to a limit that keeps a hook from looping for ever), and a focus move it asks for
happens once layout has settled. Removing a focused element there clears the focus as anywhere
else. An `ElementWindow` lays its tree out before it opens its surface to paint or take a
snapshot, so the hook may draw surfaces of its own (Composition draws one surface at a time). A painter can use the supplied surface's brushes and must balance any drawing
state it changes.

Layout skips collapsed subtrees, but a callback queued before an ancestor collapsed can still run.
To detect a missed update, save `layout_updates()` and compare it in `on_layout_updated`. The count
advances after the last layout callback of a successful update and reads zero
when detached. If a callback resizes a child, check `layout_pending()` before
relying on the element's arrangement again.

### Keyboard navigation

`set_focusable(true)` adds an element to keyboard navigation. A left press focuses the
nearest focusable ancestor, including the hit itself, without scrolling ancestor views, unless
that element called `set_focus_on_press(false)`, as a splitter does: the press then leaves the
focus where it was, in the tree or in a window it hosts. Tab and Shift+Tab traverse insertion
order and scroll a focused descendant into view (leaving the scroll offset alone when the
viewport already lies inside an element taller than it). Call `Element::scroll_into_view()` to
scroll an arbitrary element into view, and `Element::contains_focus()` to test whether focus is
on an element or one of its descendants. Shift with the vertical mouse wheel scrolls horizontal
containers. At a scroll boundary, wheel input continues to the enclosing container. Individual
drawn elements have logical keyboard
focus. Call `window.focus_element(element)` to give a drawn control both Windows and retained
keyboard focus. Disabling a retained ancestor clears focus inside it and takes the subtree
out of pointer interaction and Tab traversal.

When the focused element is disabled, collapsed, removed or clipped away, nothing has the
focus until the application chooses, as it knows best what follows. Tab and Shift+Tab go on
from where the element was. `focus(nullptr)` starts over from the first tab stop.

A window gives its first focus to the first tab stop. When it is activated again, the focus
returns to the element that had it, also when it was hidden meanwhile. If nothing had it, or
that element is gone or disabled, nothing has the focus until Tab, a press or `focus_element`.
Only a window that was hidden then uses its first tab stop, as on its first showing. With
nothing focused, keys reach the window's `on_key_preview` and `on_key_unhandled`, but no
element. Tab from a window beside or inside it enters at the first tab stop, Shift+Tab at the
last.

A window shows keyboard focus from a key press until a press of a mouse button, as the web's
`:focus-visible` does: `focus_visible()` on the window, on an element (focused and shown), and
in a control's `State` and the windowed `Button`'s say when to draw a focus ring, and
`on_focus_visible` repaints. A top-level window keeps the cue for every window inside it; keys
and presses in native controls count too when they come through `Application::run`. Native
controls show their own focus.

`set_cursor(Cursor::hand)` gives an element a pointer shape; an element without one takes its
parent's, and a `TextBox` has the text cursor. Override `cursor_at` for parts with shapes of
their own, such as a link inside a label. The window shows the shape of the element under the
pointer, or of the one that captured it for as long as it holds the pointer.

### Hosting your own tree

For a custom host, pass a callback to the tree that queues an update. Set the viewport
in DIPs at resize, then call `take_dirty_bounds()` in the queued update and invalidate
the returned window rectangle. Hit-testing, painting, and taking damage resolve pending
layout. Call `tree.paint(draw)` inside the target's render callback. This reconstructs
the surface's actual update area, including exposed layers after a move and full frames
after device loss. Use `invalidate(localRect)` for paint changes and
`invalidate_measure()` when custom content changes its desired size.

## Lookless controls

Link the optional controls target and include `<composia/Controls.hpp>`. The installed
package exports the same target as a source build. Configure Composia with
`-DCOMPOSIA_BUILD_CONTROLS=OFF` for a core-only build and installation.

```cmake
find_package(Composia CONFIG REQUIRED COMPONENTS Controls)
target_link_libraries(my_app PRIVATE Composia::Controls)
```

### Renderers and style tokens

The controls live in `composia::controls`. Every control raises `on_context_requested` for
a context menu request on it or inside it, and handles the request while a callback is
connected. A renderer receives the drawing scope, control,
current `State` and the control's `StyleTokens`. It draws in local DIPs. Set the control's
preferred size for your design. Focus, hover, press, selected state and disabled state
are available on every `Control`. The retained textbox keeps its Rich Edit painter and
text operations. Use `state_of(box)` in that painter and call `draw_text` and `draw_caret`.

An element already clips its renderer to its bounds with `D2D1_ANTIALIAS_MODE_ALIASED`.
At fractional scales such as 125% or 175%, opaque neighbors that meet between pixels can
show a blended hairline seam if each draws an antialiased `FillRectangle` to its bounds,
because the shared edge receives partial coverage while the clip snaps to pixels. Switch
to `D2D1_ANTIALIAS_MODE_ALIASED` for opaque rectangular fills and restore the previous
antialias mode afterwards, or slightly overdraw the rectangle so the element's aliased clip
defines the shared edge cleanly. To clip a label to a smaller box,
call `PushAxisAlignedClip` with `D2D1_ANTIALIAS_MODE_ALIASED`, draw the label with
`DrawTextLayout` and call `PopAxisAlignedClip`. Only the clip edges snap to pixels.
The glyphs keep their smoothing. On Intel HD Graphics 5500, `D2D1_DRAW_TEXT_OPTIONS_CLIP`
can leave gaps in later fills when an edge falls between pixels. At 125% scale, for
example, 10 DIPs span 12.5 pixels.

Supply a renderer to paint the control itself. The tokens hold the colors for the
foreground, background, accent and the text on it, hover, pressed, border, focus ring and
disabled content, with padding, corner radius and font size. A control passes its renderer
its own tokens, else those of the nearest ancestor control or `StyleScope` that has some,
else `StyleTokens{}`. Wrap content in a `StyleScope` to theme everything inside it at once.
Use `control.set_name(L"Retry")` to change a control's label and accessible name.
For content sizing, `set_label_measure` accepts a function from the name to the
intrinsic size in DIPs, including padding. The preferred size acts as a minimum.
Capture the chosen font when installing the callback and replace it on font changes.

`StyleTokens::from` turns the system appearance into tokens, dark mode, the accent color,
the text size and high contrast included, for an application that chooses to follow it:

```cpp
namespace ui = composia::controls;
auto scope = std::make_shared<ui::StyleScope>(ui::StyleTokens::from(app.appearance()),
    composia::ElementLayout{composia::ElementLayout::Kind::stack});
auto follow = app.on_appearance_changed([&](const composia::Appearance& appearance) {
    scope->set_tokens(ui::StyleTokens::from(appearance));
});
```

### Control behavior

| Control | Interaction |
| --- | --- |
| Button | A left release over the pressed button, Space, Enter or UIA Invoke runs its command. Losing capture cancels a pointer press. |
| Toggle | Pointer release, Space, Enter or UIA Toggle changes the checked state. `on_change` also observes programmatic changes. |
| RadioGroup | One Tab stop for a fixed set of choices. Arrows wrap past disabled options, Home and End go to the first and last enabled options. A press, `select` or UIA SelectionItem makes the same choice. `on_selection` runs once per change. |
| Slider | Drag on either axis. Arrows, Home, End and Page Up/Down adjust the same value exposed by RangeValue. Vertical sliders increase upwards. |
| Progress | Display a read-only range or an operation with no known end. The renderer chooses how a busy indicator moves. |
| Splitter | Drag to size the pane before the divider, keeping the keyboard where it was. Tab reaches the divider for arrows, Home, End and Page Up/Down. The axis is the direction of travel. Right, Down and Page Down increase the size. |
| TextBox | The retained editor handles text selection, clipboard, undo, IME and UIA Text. |
| AutoSuggest | Connect a single-line editor to a query. Up, Down and Page Up/Down preview results. Enter, Tab or a click accepts a choice. Escape dismisses the suggestions. |
| ScrollView | Set its content, axis and preferred viewport length. Wheel, Shift+wheel (horizontal), arrows, paging and UIA Scroll share its offset. While the content overflows, a scrollbar over the far edge widens under the pointer; drag its thumb, or press its track to page. Call `scrollbar_gutter()` for the breadth claimed by the scrollbar while present. `set_scrollbar_renderer` draws it from its track, thumb and state, instead of the thin bar in the foreground color. `set_scrollbar(false)` hides it. |
| List | One tab stop supports arrows, paging, Home/End, prefix search and single or multiple selection. Unmodified Space extends an active prefix search instead of activating or selecting. Double-click or Enter activates the current row. The list keeps Space and Enter also without one. Headings can be current without being selected. In multiple selection, Ctrl+Up and Ctrl+Down move the current row independently. Shift+Up and Shift+Down extend the range. A right click moves to the row under it before `on_context_requested` runs. A keyboard request appears below the current row. |
| Dropdown | Without a `PopupHost` above it, the list shows in a `PopupWindow` below the trigger and as wide as it, which can reach past the window's edges; the trigger keeps the keyboard either way. Open with a press, Enter, Space, F4 or an arrow. Preview with arrows or typing (unmodified Space extends an active prefix search instead of opening or committing). Click or Enter commits. Escape discards the preview. A row that cannot be selected, such as a heading, is never committed: choosing it leaves the popup open. |
| ContextMenu | A keyboard request makes the first enabled command current. A choice closes the menu, raises `on_activate`, then runs the row's command. A row whose `Items::staysOpen` is true, such as a checked option, toggles in place and leaves the popup open. |
| Menu | The popup uses menu-item roles, skips disabled commands during navigation and dismisses before executing a choice. Every choice raises `on_selection`, the same row again included. A row whose `Items::staysOpen` is true, such as a checked option, toggles in place and leaves the popup open. |

### Switches and radio groups

To draw a toggle as a sliding switch, give it the horizontal distance in
DIPs between the thumb centers. In the renderer, use the preview during a drag.

```cpp
night->set_drag_travel(22);
const float position = night->drag_position().value_or(night->checked() ? 1.f : 0.f);
```

A tap still toggles. Dragging previews a position between zero and one.
Releasing chooses the nearer end, or the direction of a quick flick. Escape
or loss of capture cancels the gesture. Only committed changes reach
`on_change` and UI Automation. Set travel to zero for click-only operation.

Give a radio group its labels and the index of the initial choice. Each option is a
control. Its renderer sees the label in `name()` and the choice in `State::selected`.
Disabling a choice keeps the selection. Tab skips a group with no enabled options.

```cpp
auto order = std::make_shared<ui::RadioGroup>(L"Order",
    std::vector<std::wstring>{L"Newest first", L"Oldest first"}, 0, composia::layout::Axis::horizontal);
for (std::size_t i = 0; i < order->children().size(); ++i) {
    order->option(i).set_renderer(drawRadio);
}
auto changed = order->on_selection([&](std::size_t i) { sortByDate(i == 0); });
```

### Sliders and progress indicators

Use `Slider::on_change` to preview a value and `on_commit` to save it once
the user finishes a drag or changes the value by keyboard or UI Automation.
Keep both connections alive.

```cpp
ui::Slider volume{L"Volume", 0, 100, 50};
auto preview = volume.on_change([&](double level) { player.set_volume(level); });
auto save = volume.on_commit([&](double level) { settings.save_volume(level); });
```

`set_value` raises only `on_change` when the value changes. If a drag loses
capture after changing the value, the next layout update reports the commit
provided the slider is still shown with that value. Closing the window ends
the drag without a commit. When a custom renderer insets the track from the
slider's edges (for example, by a thumb radius), call `set_track_inset(dips)`
so pressing on a thumb at either end does not shift the value.

For a read-only indicator, use `ui::Progress transfer{L"Copy", 0, 100}` from
`<composia/Progress.hpp>`. It starts busy. Call `transfer.set_value(50)` for
halfway and `transfer.set_value(std::nullopt)` to return to busy. The renderer
can use `value()` and the range to calculate the fill fraction. UI Automation exposes a read-only
RangeValue only while a value is available.

### Splitters

Put a `Splitter` between the panes in a row or column. Its `on_resize` handler receives
the size in DIPs and a flag. Size the pane on each change and save the size when the flag
is true, on release, a key or an automation request. If capture is lost, the last size
stands without a final notification. When the window changes size,
`set_range(minimum, maximum, value)` updates the limits and size silently.

### Suggestions for a text field

`AutoSuggest` keeps the keyboard in an existing `TextBox`. Give it the editor's
`ElementWindow`, the editor and a query. It asks for suggestions on a nonempty edit
while the editor has focus. Answer once with the labels in display order. An empty
answer leaves the popup closed. The application chooses how to search.

```cpp
ui::AutoSuggest cities(window, editor, [&](std::wstring text, ui::AutoSuggest::Reply reply) {
    reply(matchingCities(text));
});
cities.set_row_renderer(drawCity);
auto picked = cities.on_accept([&](std::size_t) { rememberCity(editor->text()); });
```

For a search off the UI thread, post the reply back with `Application::post`.
Answers for an older edit, a closed popup or a released controller do nothing.
Keep the controller for as long as the field needs suggestions and destroy it before
its window. The popup uses the list renderer and a window of its own. Accepting a
suggestion replaces the editor's text in one undoable edit. `on_accept` receives
the index in the reply only if the editor contains the whole label. A line break,
an embedded null or a label longer than the current limit closes the popup
without changing the text. `maxLength` counts UTF-16 code units. Zero means no limit.

With no preview, Tab continues to the next control. Password fields never take
suggestions. While the input method is composing text, it keeps its navigation
and acceptance keys.
UI Automation links the editor to the open list. Use `set_tokens` to match the
window's theme and call `close()` if layout moves the editor within the window.

### Context menus

Use `ContextMenu::show` with a viewport point in DIPs or pass the source
element and its `ContextMenuEvent`. For a toolbar button, call
`menu.show_below(window, *button)`. The menu can open above or beside the
button when space is tight. A second press on the button closes the menu.
If the button is completely clipped out, the call returns false.

`set_measure` receives the current `List` each time the menu opens. Return
the required menu width and default row height in DIPs, allowing room for
icons and shortcuts. The configured width and row height are lower bounds.
Separators and explicit row heights keep their sizes. Use
`set_vertical_padding` for space above and below the rows.

### Dropdowns and popups

Wrap the window content in one `PopupHost` to host dropdowns and menus above sibling
controls. It places each popup below or above its trigger according to the available
space, clips it to the host and dismisses it on outside press, focus loss or Tab.
The trigger exposes ExpandCollapse and a relationship to the open list. Because a
`PopupHost` draws its popup on the window's canvas, any overlapping `HostedVisual`
(such as a `List::set_overlay` or an animated composition visual) renders above it; a popup opened
without a `PopupHost` uses its own `PopupWindow` and is unaffected.

A look can use `Picker::set_popup_presentation` before opening. The list keeps the trigger's
width and gains `padding` outside it where space permits. `verticalPadding` adds to that above
and below the rows without making the popup wider. `ContextMenu` and `AutoSuggest` have a
`set_vertical_padding` for the same. Height limits count the rows only. `minimumRowHeight` affects default
rows only. Separators and explicit `Items::height` values keep their own sizes. Set
`alignSelection` to open over the trigger with the current row centered on it. Previewing
another row leaves the popup in place. Use `paintHost` to draw the frame behind the list in a
`PopupHost` and `prepareWindow` to style a detached window before it appears. Changing the
presentation dismisses an open popup without accepting its preview. A dropdown's default
192 DIP limit grows to fit six rows if a look raises the default row height. Supplying a
maximum height or `Items::height` keeps the original limit.

```cpp
namespace ui = composia::controls;
auto device = std::make_shared<ui::Dropdown>(
    L"Output device", ui::Items::strings({L"Headphones", L"Speakers"}));
device->set_selected(0);
device->set_popup_presentation({.minimumRowHeight = 36, .alignSelection = true,
                                .verticalPadding = 4});
device->set_renderer(draw_device_field);
device->set_row_renderer(draw_device_row);
auto selection = device->on_selection([&](ui::List::Index index) {
    if (index) { select_output_device(*index); }
});
auto content = std::make_shared<composia::Element>(
    composia::ElementLayout{composia::ElementLayout::Kind::stack});
content->add(device);
auto root = std::make_shared<ui::PopupHost>(content);
composia::ElementWindow window(app, L"Audio output", 360, 240, root);
```

### Commands and subscriptions

Commands and timers keep one callable across invocations. State captured by value in a
mutable lambda persists between button presses or ticks.

`Command` combines an action with observable availability. Share a command between buttons
and menu entries. Its availability combines with inherited disabled state. `Observable<T>`
publishes unequal values on the UI thread. Change and activation subscriptions return a
`Connection` whose lifetime controls the subscription.

## Lists and trees

A list becomes a tree when its `Items` give each row a `level` and, for rows with children, an
`expanded` state. The rows stay flat, in order, with each row's children after it: the owner
keeps the tree and lists the rows that show. Right asks to open a folded row or moves to the
first available child of an open one, and Left asks to fold an open row or moves to the parent.
`on_expand` receives those requests, and UI Automation's ExpandCollapse, on a tree item that
also reports its level; the owner changes its rows and sets them again. The list does not fold
rows for the pointer: a renderer draws the expander, and the owner toggles from `on_activate`
or from a control in the row.

### Row transitions

`List::animate_rows` reveals or closes a contiguous range from its top edge. Supply the expanded
rows for the transition and remove the departing rows on completion. The Windows compositor
drives the reveal amount. The list applies its latest value to retained layout, clipping and input,
and presents the painted rows with their hosted visuals. Calling it again on the same range
reverses from the displayed extent. A zero duration applies the destination immediately.

### Automation and menu items

A list is a List of ListItems to UI Automation, or a Tree of TreeItems when its items have
levels or expansion states. `ListRole::menu` makes it a Menu of MenuItems instead, for a popup
menu the application shows itself: one click chooses a row, as in a picker's popup, where a
list takes a double click, moving the pointer updates the active keyboard row and selection
highlight (raising `on_selection` as selectable rows are crossed, matching arrow-key navigation),
pressing on one row and releasing on another chooses the row under the release, and its rows keep
their levels but do not expand, since a menu item that expands is a submenu.

`Items::checked` gives rows a check state, such as a menu's option: UI Automation's Toggle
chooses the row, and a renderer gets `State::checked`, while `State::selected` stays the
highlight. The owner keeps the state and flips it when the row is chosen; the list reads it
again after every choice, and `refresh` reads it after a change from elsewhere.

`Items::accelerator` gives rows the shortcut that runs their command without the list, such
as `Ctrl+R`: UI Automation's AcceleratorKey. Rows draw only through the row renderer, which
reads it from `items().accelerator` and conventionally draws it at the right.

`Items::separator` makes rows lines between groups, as in a menu. A separator is never
selected, current or chosen; the arrows, Home and End, type-ahead and the pointer pass it by,
and UI Automation sees a Separator that is not content. It is `List::separatorHeight` tall
unless `Items::height` says otherwise, and draws a line in the border color, or what
`set_separator_renderer` draws.

### Viewport overlays

Use `set_overlay_renderer` on a `ScrollView` or `List` for cues that stay fixed to
the viewport. The regular renderer draws behind the content. The overlay draws
on the same surface after the children and any scrollbar, even if the content fits
or the scrollbar is hidden. It uses the view's local DIPs and current drawing clip.

```cpp
view.set_overlay_renderer([](ScopedSurfaceDraw& draw, const ui::Control& control,
                             ui::State state, const ui::StyleTokens& tokens) {
    if (!state.focusVisible) { return; }
    const auto b = control.bounds();
    draw.context()->DrawRectangle({1, 1, b.width - 1, b.height - 1}, draw.solid_brush(tokens.focus), 2);
});
```

Pass `{}` to remove the renderer. This draws on the canvas. A separate
`HostedVisual`, including one installed with `List::set_overlay`, stays above it.
To keep buttons in a row clear of the scrollbar's pointer area, call
`list.set_reserve_scrollbar_gutter(true)`. Rows otherwise occupy the full width.

### Visible rows

`on_scroll` on a `ScrollView`, and so a `List`, reports where the view is scrolled to, how far
it can scroll and how long its viewport is, after each layout that changed one of them: from the
wheel, the keys, the scrollbar, UI Automation, `set_scroll_offset`, or a change in size. A list
reports after realizing the rows of its new position. Padding lies outside the scrollable
viewport. A custom element can use `content_viewport()` to get that rectangle in local DIPs.
`List::visible_rows()` gives the partially or fully visible rows as a half-open range after
layout. `on_visible_rows_changed` reports a change to either end, including after row heights
change at the same scroll offset. An empty list or viewport has the range `{0, 0}`.

### Selection and keyboard position

Lists default to single selection. Pass `ListSelection::multiple` to a list to enable
Ctrl-click and Ctrl+Space to toggle, Shift-click and Shift+navigation to extend from the
anchor, and Ctrl+A to select every available selectable row. Ctrl+navigation moves the
keyboard row independently. Entering with the keyboard can focus a row before a selection
is made. Moving up to the start of a group shows its preceding separator when it fits.
A plain click or arrow selects one row. `selected_rows()`
gives the full selection in row order, while `selected()` and the argument to
`on_selection` give its first row. Each change of membership sends one notification.
UI Automation reports the current row as focused while the list owns the keyboard.
Requesting focus on a row reveals it and makes it current without changing the selection
or its anchor. The list remains a single Tab stop.
An automation selection query includes offscreen items, `SelectionPattern2` reports the
selection count and first, last and current selected items without enumerating every selected row,
and `ItemContainer` finds offscreen items by name, selection state or order without realizing rows.
Its virtualized item pattern can bring an item into view. Selection and enumeration leave the number
of row elements bounded by the viewport, the current row, and any row whose content holds focus.
When row indices change, the four-argument `replace_items` restores the selected indices,
current row and `selection_anchor()` together, without a selection notification.

### Dragging and row content

`on_drag_started` receives the pressed row and the original press position in list-local
DIPs once the pointer crosses the Windows drag threshold. Capture has already been released,
so the handler can start a native drag using its own payload. Dragging a selected row keeps
the whole selection. Releasing within the threshold performs the usual click.

`Items::content` puts elements over a row each time it is realized, such as a button inside
it. They draw above the row renderer and take the pointer first; a press they leave selects
the row. A row whose content holds keyboard focus stays realized while scrolled offscreen,
and list keyboard navigation or type-ahead transfers focus back to the list. `index_at` finds
the row at a point in the list, for a drop target, and `refresh`
reads a row's label again and repaints it after a change that keeps its height.

Opaque content hides what the row renderer draws. Draw what must stay in sight, such as the
focus cue, in the second argument of `set_row_renderer`. It receives the same and draws above
the content, though not above a `HostedVisual`. A call with one argument removes it, so a row
renderer of your own also replaces the cue of a look.

```cpp
messages.set_row_renderer(draw_message, [](ScopedSurfaceDraw& draw, std::size_t, std::wstring_view,
                                           layout::Size size, ui::State state, const ui::StyleTokens& tokens) {
    if (!state.focusVisible) { return; }
    draw.context()->DrawRectangle({1, 1, size.width - 1, size.height - 1}, draw.solid_brush(tokens.focus), 2);
});
```

### Default row height

`set_default_row_height` changes the height in DIPs of rows without an
`Items::height` callback. Separators keep their own height. The list preserves
the first visible row, selection and keyboard position. A height change ends a
running `animate_rows` transition. Read the current default with
`default_row_height()`. A list with uniform rows and no separators locates
any row by arithmetic.

### Variable heights

For a batch of changed heights, call `list.refresh_heights({first, end})` with
an exclusive end. The list reads only those heights. It keeps the first visible
row and its offset where possible, even if a row above it grows. A change cancels
the current row animation. Refresh labels separately with `refresh(index)`.
An empty range, a list without a height callback or identical heights return
false. An invalid range throws `std::out_of_range`. Nonpositive or nonfinite
heights throw `std::invalid_argument` and leave the old geometry in place.
When constructing a row the list queries its label, content, command and
metadata. Keep the model and the list intact until those queries finish.

For a tree, keep `Items::level` cheap. The first request for a top-level row's
position or set size can [scan the whole model](architecture.md#large-lists) on
the UI thread. Keep the old levels available until `set_items` or `replace_items`
returns. A tree with `expanded` and only top-level rows can omit `level`.

`set_overlay` lays a `HostedVisual` over all the rows. It scrolls with them, and `row_bounds`
gives each row's place in it, so an application can glide an indicator from row to row with a
compositor animation on its own visual. These document coordinates are floats. For exact
alignment far down a long list, put a visual in the row's `Items::content`.

### Virtualization

For large lists, supply an `Items` count and indexed label callback. The list realizes
the rows covering the viewport, including partially visible rows. A single-selection list also
retains its selected row when it scrolls offscreen, and any list retains a row whose content
holds keyboard focus until focus leaves it. Rows take the list's row height, or each its own
from an `Items::height` callback, which the list reads for every row when the items are set;
paging moves by the viewport's height either way. Existing rows keep their UIA identity while
realized, and each reports its place among the rows, or among its siblings in a tree, with
separators left out, as UI Automation's PositionInSet and SizeOfSet, so a screen reader counts
rows that are not realized. For indexed data sources, supply `findPrefix` to search directly. The fallback
scans labels when the user types. Call `set_items` when the backing collection changes, and
`replace_items` when the rows change under a view that stays, such as a tree row opening: it
keeps the scroll position and takes the selected and current rows from the owner.
If selection is required, the list rejects attempts to clear the last selected row.
`set_items` starts a new model with no selection. Select the initial row explicitly
or supply it to `replace_items`.
The control owns the child elements used for realization and popup placement.

When writing a virtualized scroller, keep offsets and limits as `double`.
Override `scroll_layout` to report the document extent and an origin near
the viewport so child coordinates stay small. A virtual item can return its
document position from `scroll_item_start()` to help the tree reveal it.

## Accessibility

### Controls drawn into an ElementWindow

Include `<composia/ElementAccessibility.hpp>` and call `set_accessibility` on each element
that represents a control or a meaningful group. The nearest described ancestor becomes
its UI Automation parent. Layout-only wrappers are transparent. A screen reader can walk
from a group to a custom slider and a native Rich Edit text range on the same surface.
Fragments retain their identity while attached. Removing an element disconnects its
provider, including patterns already held by clients.

```cpp
using namespace composia;
// VolumeControl derives from Element and draws the current range value in paint().
void VolumeControl::initialize() {
    set_focusable(true);
    ElementAccessibility info{.name = L"Volume", .automationId = L"volume",
                              .controlType = UIA_SliderControlTypeId};
    info.value = ElementAccessibility::RangeValue{25, 0, 100, 1, 10,
        [this](double level) { set_accessible_value(level); }};
    set_accessibility(std::move(info));
}
```

Keyboard focus, pointer hit-testing, UIA hit-testing and screen bounds use the retained
tree's arrangement, clipping and window DPI. Tab traversal reveals a focused item inside
a scroll container. A disabled control remains discoverable. Its enabled ancestors and
host window determine whether it can take focus or perform an action.

| Pattern | How to expose it |
| --- | --- |
| Invoke | Set `invoke` to the control's action. Enter and Space also activate a focused control. |
| Value | Set `value` to an `ElementAccessibility::Value` containing its current text and an optional setter. |
| RangeValue | Supply the current value, limits and small/large increments. Arrow keys, Page Up/Down and Home/End use the same setter as automation. |
| Toggle and ExpandCollapse | Set `toggle` or `expansion` to an `ElementAccessibility::Switch` with its current state and a callback that applies the requested change. |
| Level | Set `level` to an item's depth in a tree or outline, from 1. |
| Position in set | Set `positionInSet` and `sizeOfSet` to an item's one-based place among its peers and their number. Read both with `Element::position_in_set()`. A tree row counts its siblings on the first request. |
| Accelerator key | Set `acceleratorKey` to the keys that run the command, such as `Ctrl+R` on a menu item. |
| Separator | Give an element the Separator control type; it is reported as a control but not as content. |
| Selection and SelectionItem | Give a container a `Selection`, and give each item an initial `selected` state. Use `select_item` from pointer handlers. Space selects an item and Ctrl+Space adds or removes it. Selection operations enforce the container's single/multiple and required rules and call its `changed` callback. Nested selection containers manage their own items. Both Selection and Selection2 are exposed automatically; virtualized containers can also supply `count` and `item` callbacks to answer Selection2 without materializing every selected peer. |
| ItemContainer | Set `findItem` on a virtualized container to answer `IItemContainerProvider::FindItemByProperty` without realizing offscreen items (`List` supplies this automatically for enumeration, `Name` and `SelectionItemIsSelected`). |
| Scroll | Describe an element with scroll layout. UIA reads and changes the same horizontal or vertical offset used by the wheel and layout. |
| Text | Use a `TextBox`, including read-only mode, for native ranges, selections and screen geometry. A custom document renderer can supply an `ITextProvider` through `textProvider`. |

Setters run on the application's UI thread. Use `set_accessible_value` for a value change
and `set_accessibility` to replace the description. A required group selects its first
remaining item if its selection disappears. Virtual lists manage their own selection
because the selected row may be offscreen. Omitting a value setter makes
the value read-only. A control's own `on_key` can handle a key before the default action.
`labeledBy`, `describedBy` and `controllerFor` are weak relationships to accessible elements
in any window of the application, such as a field's popup list in a `PopupWindow`. Provide a translated `localizedControlType` for a custom role.

### Window-based controls

`Accessible` gives any window a UI Automation element, using only the window's public API:
the provider slot that answers `WM_GETOBJECT` (`set_automation_provider`) and the focus,
enabled, and destroy signals. Construct one with the window and its options: a name, a
control type, optionally an automation ID and a localized control type (UI Automation
expects one with `UIA_CustomControlTypeId`), an `invoke` callback for the Invoke pattern,
and `value` with an optional `setValue` callback for the Value pattern, which is
read-only without the callback.

The element reports focus and enabled changes, including those caused by ancestors, and
it is not focusable or invocable while disabled. UI Automation calls arrive on other
threads: properties are answered from state kept under a lock, and actions are posted to
the UI thread through the application, then dropped if the control is gone by then. Call
`set_name`, `set_value`, and `raise_invoked` to keep clients informed. The element
disconnects when the native window is destroyed or the `Window` object goes away,
whichever comes first; after that, `window()` is null and the provider reports the
element as unavailable. A window has at most one `Accessible`.

### Announcing a result

Use `Accessible::announce` on a window provider or `composia::announce` with
an element's `automation_peer` to report a completed action without moving
focus. Reuse the activity ID for related messages. Supply public text only.

```cpp
auto peer = composia::automation_peer(*status);
composia::announce(peer.get(), L"Download complete", L"download");
```

The call returns `S_FALSE` for a missing provider, empty text or no listeners.
Even a successful request leaves the decision to speak to the screen reader.

## Text input and native controls

An `ElementWindow` disables the Windows input method (IME) unless the focused element opts in
by overriding protected `Element::accepts_ime()` (calling `update_ime()` if that state changes
while focused). Editable non-password `TextBox` controls opt in automatically, while buttons,
lists and type-ahead controls leave IME disabled so single-key shortcuts and type-ahead keep
receiving virtual keys under CJK input methods (as a trade-off, `List` type-ahead does not use
IME composition).

`TextBox` paints directly into an `ElementWindow`. It takes part in retained layout,
clipping, z order and Tab navigation. Windows' windowless Rich Edit engine handles
Unicode shaping, IME composition, pointer selection, keyboard commands and undo history.
Use the accessible name to identify each field to screen readers.

```cpp
#include <composia/ElementWindow.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <composia/TextBox.hpp>

using namespace composia;
auto body = std::make_shared<TextBox>(
    TextBox::Options{.name = L"Message", .multiline = true, .fontSize = 18,
                     .foreground = RGB(246, 248, 250), .background = RGB(27, 42, 54)},
    L"Draft message");
ElementWindow window{app, L"Compose", 460, 200, body};
auto changed = body->on_text_changed([&] { save_draft(body->text()); });
```

### Placeholders and editing

Give an empty `TextBox` a hint with `TextBox::Options{.name = L"City", .placeholder = L"Enter a city"}`.
`draw_text` shows it outside IME composition. The hint stays outside the document,
selection and undo history. It supplies UI Automation help when no help text or tooltip
is present. A style can change `placeholderColor` without changing the hint.

Use `Options::passwordChar` for masking and `set_max_length` to limit future
input in UTF-16 code units. Zero removes the limit. Programmatic `set_text`
can still load a longer document. See [data exposed to Windows](architecture.md#data-exposed-to-windows).

The editor wraps multiline text to its arranged width and scrolls to keep the caret
visible. Set `Options::wordWrap` at construction or call `set_word_wrap(false)`
to keep long lines intact without losing the selection or undo history. The view follows
the caret sideways. The box draws no scrollbars. Call `TxGetVScroll` and `TxGetHScroll`
on `text_services()` for the range, position and page to draw your own over it, and send
`EM_SETSCROLLPOS` to move the view. Selection offsets count UTF-16 code units, with one carriage return per
paragraph. `select(0, -1)` selects the document. `replace_selection` participates in
undo and redo. `set_text` installs a new document and clears its history. Attached
editors coalesce text change callbacks on the application thread, and so does
`on_selection_changed`, which a status bar can use to follow the caret. `set_read_only(true)`
keeps selection and copying available. Selecting a match scrolls it into view even
when a separate search field has focus. Use `on_focus` to follow focus changes
and `composing()` to leave input method keys to the editor.

For an Edit menu, check `can_undo()` and `can_redo()` before enabling the
corresponding commands. Check `modified()` for unsaved edits and call
`mark_saved()` after saving the current document.

### Rich text and RTF

Choose `Options::richText` when constructing the editor. The mode is fixed for
its lifetime and cannot be combined with password masking. Use a multiline
editor for paragraphs, lists and tables. Here a selection gets its own bold
formatting as an undoable edit.

```cpp
auto rich = std::make_shared<composia::TextBox>(
    composia::TextBox::Options{.name = L"Notes", .multiline = true, .richText = true},
    L"Important notes");
rich->select(0, 9);
CHARFORMAT2W bold{};
bold.cbSize = sizeof(bold);
bold.dwMask = bold.dwEffects = CFM_BOLD;
rich->send(EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&bold));
std::string document = rich->rtf();
```

Save `rtf()` to keep fonts, paragraphs, lists, tables and pictures. Use
`text()` for the words alone. A picture counts as one selection unit. The
clipboard carries formatting by default. Use
`rich->send(EM_PASTESPECIAL, CF_UNICODETEXT)` for plain text.

`set_rtf(document)` replaces the document and resets undo history. If Rich Edit
cannot read the input, the call throws `std::invalid_argument` and leaves the
document empty. Keep a copy before replacing unsaved work. Both RTF operations
throw `std::logic_error` on a plain text box.

### Custom painting

The default painter uses the font, padding and colors in `Options`. `set_style` changes
them for the whole document without an undo step, including the font weight and italics.
Rich text keeps its own fonts. There the options give what a new document starts with, and
text without a color of its own follows `foreground`.
A custom painter
can draw its own chrome, then call `draw_text` for the shaped glyphs, selection and IME
decorations, and `draw_caret` for the blinking insertion point. `caret_bounds()` and
`selection_rectangles()` expose local DIP geometry. Keep the text origin aligned with
the element so pointer, IME and accessibility coordinates agree.

```cpp
body->set_painter([](ScopedSurfaceDraw& draw, TextBox& box) {
    const auto r = box.bounds();
    draw.context()->FillRoundedRectangle({{0, 0, r.width, r.height}, 8, 8},
        draw.solid_brush(0x1B2A36));
    box.draw_text(draw);
    box.draw_caret(draw);
});
```

### Automation ranges

An `ElementWindow` exposes its editors as UI Automation fragments. In ordinary text
fields, Composia uses live Rich Edit ranges for the Text and Text2 patterns. Edits
before a range move its endpoints. If the field leaves the tree, discard its old
peer and ranges and find the field again after it rejoins. TextEdit exposes the
active composition in the focused field.

Clients can read or replace the entire document through Value. A Value change
subscription copies the full document on each change. For large documents,
subscribe to text changes and read the ranges you need. Applications that install
their own provider on the window take ownership of its automation tree.

### Native controls

For interfaces built from child windows, `NativeControl` can host a standard EDIT:

```cpp
composia::NativeControl name{window, L"EDIT", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL};
name.set_bounds({120, 96, 400, 32});
name.set_colors(RGB(234, 242, 244), RGB(14, 22, 31));
auto changed = name.on_command([&](UINT code) { if (code == EN_CHANGE) { /* name.text() */ } });
```

`NativeControl` creates any standard control class as a child of a `Window`, places it in
DIPs, and applies a font sized in points for the window's monitor (Segoe UI 9 pt by
default), rebuilt when the DPI changes. It delivers `WM_COMMAND` notification codes to
`on_command` and `WM_NOTIFY` headers to `on_notify`. Windows does not move child windows
when the DPI changes, so set the bounds again from `on_resize` for a manually
positioned control. Use `HostedWindow` for a control placed by retained layout.
`text`, `set_text`, `show`, `set_enabled`, `focus`, and `send` cover the common operations,
and `hwnd()` serves everything else, such as `EM_SETCUEBANNER` or `BM_GETCHECK`. The
control is destroyed with its wrapper or with the parent window, after which calls throw
`ERROR_INVALID_WINDOW_HANDLE`.

`set_colors` answers the control's `WM_CTLCOLOR*` requests with the given text and
background colors, to match a composition-drawn surface. Edit fields, static text, list
boxes, and combo boxes (their edit field and drop-down list included) honor both colors.
Visual styles draw the text of check boxes, radio buttons, and group boxes in the theme's
color, so `set_colors` turns visual styles off for those controls, which then take the
classic look, and `clear_colors` restores them. Push buttons draw with system colors and
use the background only around their edges; use `BS_OWNERDRAW` or a `Button` for colored
ones.

Notifications travel through a public route: `Window::set_notification_handler` registers
a `NotificationHandler` for a child control's HWND, and the parent asks it about
`WM_COMMAND`, `WM_NOTIFY`, `WM_CTLCOLOR*`, `WM_DRAWITEM`, `WM_HSCROLL`, and `WM_VSCROLL`
from that control or from windows inside it. `NativeControl` uses this route, and so can
wrappers for other controls. The parent asks after its own `on_message`, so an override
that answers `WM_COMMAND` for every source also silences hosted controls; return
`std::nullopt` for messages you do not handle.

Child HWNDs always draw above the parent's composition content, so hosted controls sit on
top of the canvas and cannot be clipped, transformed, or animated by Composition. Embed a
common-controls version 6 manifest dependency, as `resources/composia.manifest` does, for
the themed look.

### Child windows in a retained tree

A `HostedWindow` gives a child window a place in an `ElementWindow`'s tree, for content
that keeps its own HWND: a native control, a Composia `Window` that draws on its own, or a
browser's host window. Create the window as a child of the `ElementWindow`, then add the
element where the window belongs:

```cpp
#include <composia/HostedWindow.hpp>

ElementWindow window{app, L"Settings", 480, 320, root};
NativeControl search{window, L"EDIT", WS_TABSTOP | WS_VISIBLE | ES_AUTOHSCROLL};
auto slot = std::make_shared<HostedWindow>(search.hwnd());
slot->set_preferred_size({0, 32});
form->add(slot);
```

Layout moves the window to the element's bounds. During synchronized resizing,
native children move once the parent has its new size. Ancestors clip it with a
rectangular window region, which shared composition targets follow, so a hosted window
scrolls with its container. It is hidden while it is clipped out of view, while its element
is detached, and before the element is first placed, and it is disabled with the element.
Place it nowhere else yourself: the next layout moves it back.

The element is a tab stop in insertion order, and UI Automation exposes visible
hosted windows at their retained-tree position through `IRawElementProviderHwndOverride`
(forwarding non-empty `name`, `automationId`, and `helpText` from `set_accessibility`
when set on the element).
When Tab, Shift+Tab or `focus_element`
reaches it, the window takes the keyboard focus, and Tab in the window continues with the
next element, or the previous one with Shift. A window that asks for Tab through
`WM_GETDLGCODE` keeps it. A window that moves the focus out by other means, such as a
browser raising `MoveFocusRequested`, or whose focus rests in a window inside it, calls
`leave(backwards)`.

### Composition content in a retained tree

A `HostedVisual` gives a Composition visual a place in the tree, for content the application
builds and animates in the compositor: a progress bar, an indicator that glides from row to
row, or a picture of part of the tree during a transition. The tree keeps the visual over the
element's bounds as layout and scrolling move it, clips it by the element's ancestors, and
hides it while the element is out of view or detached. The visual's parent takes the
element's size, so `RelativeSizeAdjustment({1, 1})` fills it. It lies above the tree's own
drawing, and the pointer passes through it to the elements underneath.

```cpp
#include <composia/HostedVisual.hpp>

// A busy bar that sweeps along a 3 DIP strip, in the compositor, with no render loop.
auto track = app.compositor().CreateContainerVisual();
auto bar = app.compositor().CreateSpriteVisual();
bar.Size({60, 3});
bar.Brush(app.compositor().CreateColorBrush(accent));
track.Children().InsertAtTop(bar);
auto sweep = app.compositor().CreateScalarKeyFrameAnimation();
sweep.InsertKeyFrame(0, -60);
sweep.InsertKeyFrame(1, 240);
sweep.Duration(std::chrono::seconds{1});
sweep.IterationBehavior(composia::composition::AnimationIterationBehavior::Forever);
bar.StartAnimation(L"Offset.X", sweep);
auto progress = std::make_shared<composia::HostedVisual>(track);
progress->set_preferred_size({0, 3});
```

`ElementWindow::snapshot(area)` pictures an area of the tree as it draws now, in a sprite with
a surface of its own, for a transition: put it in a `HostedVisual` over the area, change the
tree underneath, and animate the picture away in the compositor (sliding rows apart, fading
out a page), then drop it. Its surface brush uses `CompositionStretch::Fill` and its `Size()`
is the whole-pixel surface size divided by the window scale, keeping surface pixels 1:1 on
screen when placed on a whole-pixel offset (at fractional areas this can exceed `area` by less
than one pixel; reuse `sprite.Size()` when sharing the brush, and clip to `area` if an exact
DIP bound is needed). It holds the tree's own drawing only and keeps what it showed. Hosted
visuals and child windows are excluded. Rebuild the snapshot if device loss clears it. Custom
hosts paint an area with `ElementTree::paint(draw, area)`.

## System appearance

Composia leaves the look of an application to the application, and tells it what Windows
asks for. `Application::appearance()` is an `Appearance`:

- `dark`: the app mode in Settings is dark.
- `highContrast`: a contrast theme is on. Draw with `colors` and nothing else then; users who
  turn it on rely on those colors to read the screen.
- `accent`, `textScale` (the accessibility text size, 1 to 2.25), and `animations` (whether
  animation effects are on).
- `colors`: the system colors, such as `window`, `windowText`, `buttonFace`, `highlight`, and
  `grayText`, as 0xRRGGBB like every color `ScopedSurfaceDraw::solid_brush` takes.

### Respond to settings changes

When the user changes a setting, Windows tells the top-level windows, and `UISettings` reports
changes to colors and text size. The application reads the settings again and, only if they
changed, runs every window's `on_appearance_changed`, invalidates every window, and then runs
the `Application::on_appearance_changed` subscribers. A window that paints from
`appearance()` is therefore repainted with the new settings without code of its own.

### Title bar color

The title bar and frame belong to Windows by default. `Window::set_dark_title_bar(bool)` draws them dark
or light; Composia does not follow the system by itself, so call it with
`appearance().dark`, in the constructor and in `on_appearance_changed`. With "Show accent color on title bars" on, Windows draws the accent instead.

## Button

```cpp
composia::Button close{window, L"Close"};
close.set_bounds({24, 24, 160, 44});
auto clicked = close.on_click([&] { PostMessageW(window.hwnd(), WM_CLOSE, 0, 0); });
```

`Button` is a child window built only on the public mechanisms above. It owns the behavior:
pointer capture and cancellation, Space and Enter, Tab and Shift+Tab focus, its enabled state
(including a disabled parent), and an `Accessible` with the button role and the Invoke pattern.
`set_label` changes the label and the UI Automation name.

### Customize the painter

How it looks is up to its painter, a function that draws the whole client area from a
`Button::State`: the label, already laid out and centered, the appearance, and whether the
button is hovered, pressed, focused, and enabled. A child window cannot show its parent through
it, so the painter fills every pixel, including any corners outside a rounded shape:

```cpp
composia::Button save{window, L"Save", [](composia::ScopedSurfaceDraw& draw, composia::numerics::float2,
                                         const composia::Button::State& state) {
    draw.context()->Clear(D2D1::ColorF(state.pressed ? 0x005A9E : 0x0078D4));
    draw.context()->DrawTextLayout({0, 0}, state.label.layout().get(), draw.solid_brush(0xFFFFFF));
}};
```

Without a painter, `Button::paint_default` draws a flat button with a border and a focus
outline in neutral light or dark colors, or in the system colors under high contrast; a painter
can call it and draw over it. `set_painter` replaces the painter. `examples/clock` gives its
button its own rounded look.

## GPU content

Composia composes; it does not render 3D or run a render loop. An application draws with
Direct3D 11, through `app.graphics().d3d_device()` and `d3d_context()` and any library it
likes, into one of two surfaces that sit in the visual tree, where Composition clips,
transforms, animates, and composes them like any other visual:

- `SwapChainSurface` is a DXGI swap chain made for Composition, for Windows 10 and later.
  Put its `brush()` on a sprite visual sized to it in DIPs, resize it in pixels with the
  visual, and call `present` with a callback that draws into the back buffer.
- `TextureSurface` wraps an `ID3D11Texture2D` as a composition texture, with no copy. It
  needs a recent Windows 11 runtime and driver support, which `TextureSurface::supported`
  reports. Before writing a texture, check `available()`, which polls the compositor's
  availability fence, and rotate several textures to avoid waiting. Availability does not
  synchronize other threads writing the same texture.

```cpp
composia::SwapChainSurface frame{app, {1280, 720}};
sprite.Brush(frame.brush());
frame.present([&](ID3D11RenderTargetView* target, ID3D11Texture2D*) {
    const float clear[]{0.1f, 0.1f, 0.1f, 1};
    app.graphics().d3d_context()->ClearRenderTargetView(target, clear);
    // Draw the scene into target here.
});
```

### Frame timing and recovery

Neither surface runs a render loop or a frame clock. Composition keeps showing the last
frame and runs its own animations without new frames, so present only when the content
changes: after input, new data such as a decoded video frame, a resize, or a device
replacement. Content that changes continuously brings its own timing, such as its video
source's frame events. Direct3D objects belong to the device that made them: after a
device replacement, `SwapChainSurface` rebuilds its swap chain, empty, on the next
`present` or `resize`; recreate your own textures and other device objects, and present
again from the repaint that recovery triggers. See the magnifier in `examples/lens`.

## Virtual surfaces

A [`CompositionVirtualDrawingSurface`](https://learn.microsoft.com/en-us/uwp/api/windows.ui.composition.compositionvirtualdrawingsurface)
can be far larger than any bitmap: 1,048,576 pixels square would need 4 TiB as an
ordinary BGRA bitmap. `VirtualSurface` draws only the tiles covering a viewport plus one
tile of overscan, then trims everything else from the surface, so scrolling away releases
old regions and coming back redraws them. It suits maps, document pages, and image
editors.

```cpp
composia::VirtualSurface document{app.graphics(), {1000000, 1000000}};
app.render([&] {
    document.update({0, 0, 1200, 800}, [](composia::ScopedSurfaceDraw& draw, const RECT& tile) {
        // Draw the document region `tile` at local (0, 0); it starts transparent.
        draw.context()->Clear(D2D1::ColorF(0xFFFFFF));
    });
});
auto brush = app.compositor().CreateSurfaceBrush(document.surface());
```

### Document coordinates

Sizes, viewports, and tiles are in document pixels, independent of DPI; the painter draws
in tile-local pixels at 96 DPI, which keeps precision at distant coordinates. Show the
surface through a surface brush with `Stretch(None)` and zero alignment ratios, and scroll
and zoom with the visual's offset and scale. `invalidate(rect)` marks tiles for repainting
by the next `update`; `clear()` releases every tile; `resize()` changes the document size
and releases every tile. A device replacement invalidates the cache on the next `update`.
Call `update` on the UI thread, inside `Application::render`, and do not reenter the
surface from the painter.

Moving within the same retained tiles can skip drawing entirely. The next
`update` paints only missing or invalidated tiles. An empty viewport releases
them all.

### Cache limits

Dimensions are at most 2²⁴ pixels. Tiles are 64 to 2048 pixels square, 512 by default, and
one viewport may retain at most 256 tiles by default; a larger viewport throws
`HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_MEMORY)` before changing anything, so an application
that zooms out must keep its viewport within the budget. `cached_tiles()` and
`retained_pixel_bytes()` report what the surface keeps; the byte count estimates the BGRA
content, not GPU memory, which includes driver allocation granularity and compositor
overhead.

## Screen capture

`ScreenCapture` wraps the
[Windows Graphics Capture](https://learn.microsoft.com/en-us/windows/apps/develop/media-authoring-processing/screen-capture)
frame pool and session. It takes a `GraphicsCaptureItem` from the system picker, from
`IGraphicsCaptureItemInterop` for a window or monitor, or from
`GraphicsCaptureItem::CreateFromVisual`, polls a free-threaded frame pool with
`next_frame()`, and follows the target's size. Frames are BGRA textures on the device
passed to `start`.

For event-driven capture, see [Lens](../examples/lens/README.md). Its
`frame_pool().FrameArrived` callback posts a window message. The UI thread
then calls `next_frame()` to take the latest frame, skipping older ones.
A null result can mean the pool is adapting to a resize or there is no new
frame. Check `target_closed()` before treating it as the end of capture.

### Frame lifetime and device changes

To show captured content, copy each frame on the GPU into a texture of your own before
closing the frame; that keeps the capture's buffers independent of the compositor. Close
every frame before polling again, recreating, or stopping. After a device replacement,
call `recreate` with the new device. `target_closed()` reports a target that went away;
the closed callback only sets that flag and never touches a window. Call everything on
the UI thread. Capture is an SDR BGRA source: it does not record files, capture audio, or
tone-map HDR displays. `ScreenCapture::supported()` reports whether the system supports it.

## Graphics device loss

The application registers for Direct3D device removal and watches for it alongside the
message queue, also while idle. If hardware initialization falls back to software rendering
(when `forceWarp` is false), `GraphicsDevice::software()` reports true and `Application::run`
also watches `GraphicsDevice::adapters_changed_event()` (`IDXGIFactory7::RegisterAdaptersChangedEvent`)
and calls `GraphicsDevice::try_recover_hardware()`, switching back to hardware only when a
hardware adapter succeeds without disturbing existing surfaces otherwise. `Application::render`
runs a drawing operation and, if it fails with device loss, replaces the device and runs it
once more; a second loss, or any other error, propagates. `CompositionWindowTarget::render`
and `SwapChainSurface` draw through it; call `VirtualSurface::update` and your own drawing
inside it.

### Resource lifetime

`GraphicsDevice::recreate` replaces the Direct3D and Direct2D devices and moves the
Composition graphics device onto them, so visuals and surfaces survive and only their
content must be drawn again. It prepares the new device and its removal registration
before switching Composition; if anything fails, nothing changes. On success the
generation and `GraphicsDevice::device_token()` advance, `GraphicsDevice::on_recreated`
subscribers, each `ElementWindow`'s retained elements (`Element::on_graphics_recreated`),
and each window's `on_graphics_recreated` run, and every window is invalidated.
A standalone `ElementTree` without an `ElementWindow` should call
`ElementTree::notify_graphics_recreated()` from its own `GraphicsDevice::on_recreated`
handler. Retained elements caching Direct2D resources can key them by
`ScopedSurfaceDraw::device_token()` without holding a strong `ID2D1Device` reference.
Recreate device-dependent objects you own there. Holding a device pointer does not extend
its life past a replacement.

## Errors

Composia reports failures with exceptions:

- Windows and graphics failures throw `wil::ResultException`, or `winrt::hresult_error`
  from C++/WinRT calls, carrying the `HRESULT`. Invalid arguments are `E_INVALIDARG`;
  operations on a destroyed window are `HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE)`.
- Misuse of lifetimes or threads, such as a call from another thread, closing the
  application while windows exist, or a second `Accessible` on a window, throws
  `std::logic_error`. `layout::stack` throws `std::invalid_argument`.
- An exception from a message handler cannot cross the window procedure. The window
  keeps it (`Window::rethrow_callback_error` rethrows it) and reports it to the
  application, whose `run()` rethrows it. Exceptions from posted callbacks reach `run()`
  or `close()` the same way.

Destructors never throw; they log what they cannot report.

## Diagnostics

Composia reports its diagnostic events, such as graphics device creation and the fallback
to WARP, device loss and removal, appearance changes, and shutdown, as `event=name key=value` text at an info
or warning level. They go to `OutputDebugString` unless `set_log_handler` in
`composia/Log.hpp` routes them elsewhere, such as an application's own log. Set the handler
before creating the `Application` to see every event; Composia depends on no logging
library.

For privacy, keep diagnostics to event names, error codes and device or
appearance state. See [data exposed to Windows](architecture.md#data-exposed-to-windows)
for text fields, clipboard, screen capture and accessibility.
