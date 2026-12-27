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

Windows shows a new size before the application has heard of it. Content laid out from the right
or the bottom then trails behind a dragged edge, and jumps when the window is maximized. A
top-level window with composition content can prepare each size instead:

```cpp
MainWindow::MainWindow(composia::Application& app)
    : ElementWindow(app, L"Notes", 960, 640, build_content()) {
    set_synchronized_resize(true);
}
```

`on_resize`, layout and painting then run as an update of their own while Windows still asks for
the new frame. Composia waits for the compositor to begin a frame and commits right before the
size takes effect. Handlers keep using `client_pixels()` and `client_bounds()`, which already
give the next size. `GetClientRect`, `GetWindowRect` and conversions to screen coordinates still
give the current one, so place other top-level windows from `WM_WINDOWPOSCHANGED`. Shared panes
are prepared with the window. A native window in a `HostedWindow` moves once its parent has the
size. The first showing and the sizes of a hidden window are not prepared.

The compositor clock needs Windows 11. Windows 10 commits without the wait. HWND geometry and
composition remain separate systems, so a size that takes longer than a frame to paint can still
show for a moment without its content.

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

`resize-*` tests cover synchronized sizes: what handlers see and when, one paint for each size,
maximizing, minimizing, hidden windows, DPI messages, nested sizes, failures, closing, updates,
grouped sizes, hosted windows and window shapes.

`pane-*` tests cover rejected setup, destruction, nested updates, errors, rectangular clipping,
sibling order, target DPI scaling, and full-range resizing. Whole-window captures include a
populated pane, a shared Button with hover updates, and a native buffered EDIT. They check the
reader edge for copied content, compare search-text pixels, and verify that an explicit commit
inside an unfinished update cannot expose temporary geometry. Hardware and WARP variants run
the same checks. DPI geometry checks exercise 96, 120, 144 and 192 DPI; capture uses the current
desktop's actual scale. Real monitor transitions remain a separate desktop qualification.
