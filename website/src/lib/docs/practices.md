## Keep the message loop responsive

Let `Application::run` wait for messages and device removal. Use a compositor animation for motion, a dispatcher timer for a delay and a worker for expensive computation. Hand the result back with `Application::post`. Keep the application alive until every thread calling `post` has finished.

For example, a draft editor can wait for a quiet period before queuing a save. Here `body` is a retained `TextBox` and `queue_save` is an application callback that accepts a copy of the document.

```cpp
composia::Timer idle{app, [&] {
    queue_save(body->text());
}};
auto edits = body->on_text_changed([&] {
    idle.start(std::chrono::milliseconds{500});
});
```

Every edit restarts the timer. Keep both local objects alive through the message loop. Declaring the connection last disconnects it first on scope exit, before the timer and the editor disappear. Make a separate decision about pending edits when the window closes.

[Timer](/docs/timer/) · [Application lifecycle](/docs/application-lifecycle/)

## Plan for reentry

A modal loop can run a queued callback while the original handler is still on the stack. A callback can also cause the window that scheduled it to close.

- Store a `Connection` for each active subscription. Let it go when its owner stops listening.
- Use a `Lifetime` guard for deferred work that captures an owner. If an operation can destroy the owner after entry, take a `watch()` predicate first and check it before touching the owner again.
- Keep the tree and window alive throughout dispatch. Use `Application::retire` for a window held by a unique pointer when destruction needs to wait for dispatch to finish.

[Guarded callback example](/docs/architecture/#callback-lifetime) · [Signal and Connection](/docs/signal/)

## Invalidate the smallest useful area

| Change | Response |
| --- | --- |
| A swatch changes color | Invalidate its local rectangle. |
| Text changes its preferred size | Call `invalidate_measure()` on the custom element. |
| A blur samples pixels beyond the dirty rectangle | Use [a damage expander](/docs/elements/#expanding-damage-for-effects) to include all affected pixels. |
| A transition moves painted elements and hosted visuals together | Call `ElementWindow::request_frame()` to present them together. |
| A splitter moves several panes | Set bounds inside a single `Application::update`. |
| A list row changes its label | Call `refresh(index)`. |
| A range of rows changes height | Call `refresh_heights({first, end})` with an exclusive end. |
| A new graphics device replaces the previous one | Rebuild the device-dependent resources you own and paint a full image. |

A partial paint still needs to reproduce every intersecting layer. Draw in the supplied scope and use `update_bounds()` to skip work outside the clip. A device-loss retry can invoke the painter twice. Keep actions such as saving a file or advancing the model outside the painter.

[Drawing scopes](/docs/drawing/#drawing-scope) · [Device recovery](/docs/recovery/) · [Resizable panes](/docs/resizing/)

## Choose when to save

Use [`Slider::on_change` for a live preview and `on_commit` for saving](/docs/controls/#sliders-and-progress-indicators). A [splitter](/docs/controls/#splitters) supplies a final flag instead. If the pointer loses capture, the slider can still report a commit on the next layout update, while the splitter omits its final notification.

## Use the right coordinate space

Place child windows and retained elements in DIPs. Use client pixels for swap-chain buffers, screen pixels for popup anchors and document pixels for virtual surface tiles. Convert at the boundary. For example, use `pointer_position_from_screen` for a wheel message and `pointer_position` for a client-relative mouse move.

Keep a custom text painter’s origin aligned with the editor so the caret, selection, IME and accessibility geometry agree.

During [synchronized resizing](/docs/resizing/#check-resize-handlers-when-upgrading) use `client_bounds()` for DIPs or `client_pixels()` for pixels. Defer screen placement until `WM_WINDOWPOSCHANGED`. For a popup anchored to a retained element, [pass the element directly](/docs/elements/#popup-windows).

[Window conversions](/docs/window/#dpi-conversions) · [Text input](/docs/text-input/) · [Virtual surfaces](/docs/virtual-surfaces/)

## Check the interface without a mouse

1. Tab through the interface in both directions. Make sure every interactive control has a visible focus cue and scrolls into view.
2. Use the keyboard to invoke actions and change values. Verify that UI Automation reports the same state.
3. Switch Windows to a contrast theme and increase the text size. Use system colors in high contrast and check that labels still fit.
4. Review accessible names, announcements and diagnostic messages for private data. Password masking leaves the underlying text available to the application.

[Accessibility patterns](/docs/accessibility/) · [Screen-reader checks](/docs/testing/#screen-reader-and-inspection-tests) · [Data exposed to Windows](/docs/architecture/#data-exposed-to-windows)
