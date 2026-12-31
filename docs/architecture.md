# Architecture and ownership

Composia supplies native Windows UI building blocks. The application owns its data,
worker scheduling and visual design. UI objects belong to the UI thread.
Use `Application::post` to hand work back from a worker.

## Choosing a dependency

| Need | Include under `composia/` | Link |
| --- | --- | --- |
| Geometry, input values, signals, callback guards | `Layout.hpp`, `Input.hpp`, `Signal.hpp`, `Lifetime.hpp` | `Composia::UI` |
| Retained layout, hit testing, input and focus | `Element.hpp` | `Composia::UI` |
| Measured labels, decoded images and painted backgrounds | `Text.hpp`, `Image.hpp`, `Panel.hpp` | `Composia::UI` |
| Plain text, rich text and native child controls | `TextBox.hpp`, `NativeControl.hpp`, `HostedWindow.hpp` | `Composia::UI` |
| Window frames, keyboard shortcuts and popups | `Window.hpp`, `PopupWindow.hpp` | `Composia::UI` |
| Native window, composition and UI Automation | `ElementWindow.hpp`, `ElementAccessibility.hpp` | `Composia::UI` |
| Observable state and actions | `Command.hpp` | `Composia::Controls` |
| Buttons, toggles, radio groups, sliders, splitters and scrolling | `Control.hpp` | `Composia::Controls` |
| Read-only progress and busy indicators | `Progress.hpp` | `Composia::Controls` |
| Lists, dropdowns, menus and search suggestions | `List.hpp`, `Picker.hpp` | `Composia::Controls` |

`Controls.hpp` includes the optional controls API. UI builds independently.
Each public header compiles on its own. Value types, element declarations,
commands, basic controls and `List.hpp` stay free of `windows.h`.

The [layers test](../tests/CheckLayers.cmake) checks include direction. On Ninja
it also checks transitive UI dependencies for controls headers. After a full
Release build, run `ctest --preset release -R '^layers$' -V` for per-header
dependency counts. Compare on the same toolchain since counts include system headers.

## From input to pixels

1. `Application` waits for Windows messages, graphics device removal, and (after
   an automatic software fallback) DXGI adapter changes. It calls `commit()` after
   each dispatched message and rechecks the wait after at most 64.
2. `ElementWindow` converts input to DIPs. The tree resolves layout and the hit
   target. Pointer and key events bubble over a retained route. A handler can
   detach a node. Dispatch skips nodes that have left the tree.
3. Hover enters parent first and leaves child first. A nested transition can
   supersede the route. Keep the tree and window alive for the entire dispatch.
   Use `Application::retire` to release a window handling a message. A posted
   callback can run before dispatch returns if a handler opens a modal loop.
4. Invalidation schedules one update until the host drains the dirty bounds.
   Several rectangles merge into a bounding rectangle. A repaint rebuilds every
   layer intersecting that area. A new graphics generation requires a full image.
5. The system compositor runs submitted animations. An idle application needs
   no polling loop. See [resizing](resizing.md) for shared pane transactions.

## Callback lifetime

A parent owns its children. A `Connection` controls a subscription. Disconnect
skips future calls and releases captures after active calls finish. Callbacks
may run inside modal message loops. To abandon queued work when an owner closes,
keep a `Lifetime` member and use it where the work is posted.

```cpp
class Pane {
    composia::Lifetime lifetime_;
    void refresh();
public:
    void schedule(composia::Application& app) {
        app.post(lifetime_.guard([this] { refresh(); }));
    }
    void close() { lifetime_.end(); }
};
```

End the lifetime before teardown that can reenter the message loop. The guard
checks on entry. If calling application code could destroy the owner, take
`auto alive = lifetime_.watch()` first and check `alive()` before using the
owner again. Run the check, callback and teardown on the same UI thread.

## Large lists

The owner supplies indexed data. The list owns selection, keyboard position,
range anchor and realized elements. Its UI Automation providers expose this state
to clients. Tokens identifying the rows change on model replacement.

Fixed-height geometry uses arithmetic. Variable-height geometry groups 32 rows
per leaf in a tree of subtree sums and minimum heights. Full model replacement
reads all supplied heights and separator flags. Changing a contiguous range
reads just that range and rebuilds its blocks and their ancestors. The index
update costs O(k + log n) for k consecutive rows out of n. Layout also visits
realized rows. A small height update preserves the identity of rows that remain
realized. See the [interaction benchmark](../benchmarks/README.md).

Realizing a tree row reads its own level. A request for a position or set size
reads levels out to the nearest shallower row on either side, skipping spans
already counted. Every group inside the span is complete. The list counts them
together, keeping a position, size and parent for each run of siblings. A
separator can end a group but never counts as a sibling. UI Automation and
`Element::position_in_set()` share the index until the items change. Without
a level callback the list counts rows directly, skipping separators.

Scroll offsets and limits use double precision. A list places realized rows from
an origin near the first visible row. Between changes of origin the canvas moves
as a unit. Pointer input and drawing then use small, local coordinates even far
down the list. A whole-list overlay still uses single-precision document
coordinates. For precise alignment in a very long list, put a visual in the
row's content.

## Data exposed to Windows

Accessible names, values and announcements can reach assistive technology.
Send public text only. `Accessible::announce` and `composia::announce` group
notifications by activity ID. A successful request cannot guarantee speech.
Password fields disable copy and cut and mark the field protected. Windows may
return masked characters. The application can still read the actual text.
Masking provides no secure-memory or screen-capture guarantee.

Clipboard contents belong to the window station and can outlive the application.
The clipboard test runs in its own station. Screen capture starts only when
requested. Limit its target and duration to the operation the user chose.
Composia sends diagnostic events to the debugger or the application's handler.
Keep labels, input, document content and credentials out of logs.
