# Resizable composition panes

Use shared targets for panes that move together inside a window. They keep pane positions,
rectangular clips, backgrounds and drawing surfaces in one composition tree. The HWNDs still
provide input, focus, accessibility and native-control hosting.

Create the top-level window and each composition pane with `Window::Content::composition`.
Create their targets with `CompositionWindowTarget::Hosting::shared`, parent first:

```cpp
class Pane : public composia::Window {
public:
    Pane(composia::Application& app, HWND parent = nullptr)
        : Window(app, L"Pane", 640, 480, Content::composition, parent),
          target_(*this, composia::CompositionWindowTarget::Hosting::shared) {}

private:
    void on_resize() override { invalidate(); }
    void on_paint() override {
        target_.render(*this, [](composia::ScopedSurfaceDraw& draw, composia::numerics::float2) {
            draw.context()->Clear(D2D1::ColorF(0x202830));
        });
    }
    composia::CompositionWindowTarget target_;
};
```

The composition creation mode applies `WS_EX_NOREDIRECTIONBITMAP` before HWND creation. A
shared target rejects an incompatible HWND, a second shared host, or a child whose immediate
parent has no shared target. It manages the transparent child style and prevents copying old
composition pixels during native moves. `Button` joins a shared parent automatically; under a
standalone parent it keeps its own target.

## Finish layout and painting together

Call `Application::update` from a resize or splitter handler:

```cpp
app.update(mainWindow, [&] {
    list.set_bounds({0, 64, divider, height - 64});
    reader.set_bounds({divider, 64, width - divider, height - 64});
    // Invalidate any content whose data changed without changing its size.
    list.invalidate();
});
```

The callback finishes layout first. Composia invalidates the root, synchronously paints pending
regions in its same-thread subtree, and then commits the composition update. Nested calls join
the outer update. Calls to `commit()` during the operation are deferred, including calls from
paint callbacks. A layout or paint exception propagates without committing the incomplete
operation. Native window changes are not rolled back. An update that continually requests more
updates from painting is rejected rather than looping forever.

Shared targets invalidate themselves on size and DPI changes. Composia retains their pending
paint requests even when Win32 defers a transparent child's paint behind a sibling. If device
recovery invalidates an already painted pane, the update paints it again before committing.

`commit()` alone only submits prepared visual changes; it does not perform layout or paint
pending invalid regions. Avoid pumping messages, waiting for input, or doing slow work inside an
update. Those actions can expose partially changed native windows or delay the UI thread.

## Keep the content with the edge of the window

Windows can show a new size before the application paints it. Content laid out from the right
or the bottom then trails behind a dragged edge. Composia prepares each size automatically for
resizable top-level windows created with `Window::Content::composition`. This includes an
ordinary `ElementWindow` with a standard, extended or resizable borderless frame.

The choice follows `WS_THICKFRAME` at creation and survives a switch to full screen. Fixed
windows and popups skip the wait so that a change such as opening a menu stays immediate.
Child panes follow their host. Native content and windows created with raw extended styles
keep their existing timing. Check `window.synchronized_resize()` to see the selected mode.

### Check resize handlers when upgrading

Use `client_pixels()` or `client_bounds()` to lay out content. During a synchronized resize,
`on_resize`, layout and painting run while Windows is still asking for the new frame.
`GetClientRect`, `GetWindowRect` and conversions to screen coordinates still describe the old
window. Move layout from a raw `WM_SIZE` handler to `on_resize` so it runs before painting.
Move composition drawing from a raw `WM_PAINT` handler to `on_paint`. Composia can paint a
prepared size directly and validate the area without sending a `WM_PAINT` message.
Place other top-level windows from `WM_WINDOWPOSCHANGED`. Independent renderers such as
`SwapChainSurface` present on their own schedule. If a renderer needs the new native size in
`on_resize`, opt out in the constructor before showing the window.

```cpp
MainWindow::MainWindow(composia::Application& app)
    : ElementWindow(app, L"Notes", 960, 640, build_content()) {
    set_synchronized_resize(false);
}
```

An explicit `true` still works, including for a fixed top-level composition window. Calling the
setter on a child or a window created without `WS_EX_NOREDIRECTIONBITMAP` throws `E_INVALIDARG`.

### Frame timing

Composia prepares shared panes with the window. A native window in a `HostedWindow` moves once
its parent has the size. The first showing and the sizes of a hidden window are not prepared.

If `on_paint` invalidates its own window to request the next animation frame, Composia leaves
that request for `WM_PAINT` after the size takes effect. An explicit `Application::update`
still requires painting to finish. Continually invalidating during that update is an error.

On Windows 11, Composia waits up to 20 ms for the compositor to begin a frame after painting,
then commits right before the size takes effect. Windows 10 commits without the wait. HWND
geometry and composition remain separate systems. Even after a successful wait, a commit can
span a frame boundary and the content and edge can move one frame apart. At 160 Hz a frame
lasts only 6.25 ms. Slow layout or painting can also reduce how often the window changes size.
Keep disk access and other slow work out of both callbacks.

During an interactive drag, a synchronized shared top-level target can fit its canvas to
the live client area between paints. If a frame is missed, the image can stretch briefly
as the edge moves. At the intended size the surface matches the client pixel for pixel.
Child panes, standalone targets and surfaces explicitly sized with `resize` keep their own
dimensions. When painting a root with additional visuals, including a `HostedVisual`,
Composia keeps an explicit size for expressions and custom layout. If you insert an overlay
directly during a drag, invalidate the window so the next paint accounts for it.

Use `CompositionWindowTarget::logical_size()` for the prepared size in DIPs. When the canvas
alone follows the frame, the root and canvas use `RelativeSizeAdjustment` and their base
`Size()` is zero. Composia restores the explicit size at `WM_EXITSIZEMOVE`. Start captures
of the root visual outside a drag, or opt out if the base size must always be available.

Some changes pass through more than one size, such as from full screen back to a maximized
window. Group them:

```cpp
window.group_resizes([&] {
    restore_styles();
    ShowWindow(window.hwnd(), SW_MAXIMIZE);
});
```

Each size is still prepared and committed, but only the first one waits for the compositor, so
all of them can fit between two frames.

An update that is already in progress has yet to finish its own layout, so a size that changes
inside `Application::update` is not prepared. The update paints and commits it at the end. The
same goes for another window that changes its size while this one is prepared. Set sizes from
input or a posted callback rather than from `on_layout_updated`, where the new layout is not
complete yet.

## Native text and compatibility

For an EDIT embedded beside moving composition panes, request an opaque native buffer:

```cpp
composia::NativeControl search{mainWindow, L"EDIT", WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
    L"", 0, composia::NativeControl::Painting::buffered_edit};
```

This mode is restricted to EDIT controls. It keeps their pixels through resize and avoids a
separate background erase. Text editing, selection, undo, IME and accessibility stay native.
Embed Composia's supplied application manifest, as with the other native-control examples.
Other controls retain their normal painting behavior. Windows owned by another thread or
process, such as a browser, retain their own update schedule.

Shared child targets support rectangular HWND regions. Nonrectangular regions and reparenting
are reported as errors; recreate the pane under its new parent instead. Destroy child targets
before the parent target, and targets before their Window and Application. Native parent-window
destruction removes the host registrations even if the C++ child objects still exist.

Use `Hosting::standalone` or the original compositor/device/HWND constructor when an independent
target is intentional. Raw HWNDs and composition objects remain available, but direct changes
to their styles, visual parenting or presentation bypass the shared-pane contract. Native HWND
painting and composition are separate systems: this API does not promise a transaction across
arbitrary native controls, external renderers or long-running application callbacks.

## Regression coverage

`resize-*` tests cover the default and opt-out, what handlers see and when, requests for the
next animation frame, one paint per drag step on standard and extended frames,
maximizing, minimizing, hidden windows, DPI messages, nested sizes, failures, closing, updates,
grouped sizes, hosted windows and window shapes.

`pane-*` tests cover rejected setup, destruction, nested updates, errors, rectangular clipping,
sibling order, target DPI scaling, and full-range resizing. Whole-window captures include a
populated pane, a shared Button with hover updates, and a native buffered EDIT. They check the
reader edge for copied content, compare search-text pixels, and verify that an explicit commit
inside an unfinished update cannot expose temporary geometry. Hardware and WARP variants run
the same checks. DPI geometry checks exercise 96, 120, 144 and 192 DPI; capture uses the current
desktop's actual scale. Real monitor transitions remain a separate desktop qualification.
