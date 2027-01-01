# Changelog

Composia follows [semantic versioning](https://semver.org). Before 1.0, a minor version may
change the API; each change is listed here.

## 0.4.0 (unreleased)

Development installs identify themselves as `0.4.0-dev`. Request the 0.4
line with CMake or pin a source commit. The release overlay stays on 0.3.0.
The new wheel fields follow the original `PointerEvent` fields so positional
initializers keep their modifiers and double-click flag. Code written against
an intermediate checkout should assign the wheel fields by name.

### Added

- `PopupWindow::show_aligned` also accepts an `ElementWindow` and `Element`,
  matching press hit-testing at fractional DPI just as `show_below` does.
- `Element::on_graphics_recreated` and `ElementTree::notify_graphics_recreated`
  let retained elements drop device-dependent resources when the graphics device
  is replaced; `GraphicsDevice::device_token` and
  `ScopedSurfaceDraw::device_token` identify the active Direct2D device across
  replacements and distinct `GraphicsDevice` instances without pinning
  `ID2D1Device`.
- Derived elements can use `content_viewport()` for the local rectangle inside layout padding.
- `Window::Frame::extended` gives applications room in the title bar while Windows
  keeps the caption buttons. Use `ElementWindow::set_title_bar` with a retained
  element or `Window::title_bar_metrics` for custom layout. The standard Windows
  frame remains the default.
- `Window::set_minimum_size` sets the smallest client size in DIPs, in place of an answer to
  `WM_GETMINMAXINFO`. That one counts the frame, in pixels of a DPI that changes.
- `List::set_default_row_height` changes the height of all rows without an `Items::height` that
  returns the same for each.
- `Slider::on_commit` reports the value once a drag has ended, by release or by losing the
  capture, and after a change by keys or UI Automation. The next layout update reports a lost
  capture, unless the slider is hidden by then.
- `Element::layout_updates` counts the layout updates that the tree has completed. An element that
  was hidden can tell by it in `on_layout_updated` that it missed some.
- `Window::on_key_unhandled` gives shortcuts on plain keys what the focused element, an editor or
  a control inside the window left. An application no longer has to know which control uses which
  keys.
- `ContextMenu::set_measure` lets a look give a menu the width and row height that its text needs.
- `ContextMenu::show_below` opens a menu below a button. A press on the button then closes the
  menu for good. A menu shown at a point under the button closed and opened again.
- `PopupWindow::Below::leading_or_beside` places a popup beside its anchor rather than shorten it
  to the room below or above, as `ContextMenu::show_below` does.
- `PopupWindow::show_below` also takes an element. A press then counts as one on the anchor
  exactly where it reaches the element, also where that ends inside a pixel, as at 125 % scaling.
- `ElementWindow::screen_bounds` gives an element's rectangle in screen pixels, for a popup
  or a drag.
- `Element::set_hit_testable(false)` lets the pointer through a container that only arranges
  content over other elements. Its children still take the pointer.
- `set_row_renderer` of a list, picker, menu or suggestions takes a second renderer, which draws
  above the content of a row. Opaque content hid the focus cue of the current row. Calls through
  a pointer to one of these member functions have to pass both.
- `ScrollView::set_overlay_renderer` draws viewport cues above the content
  and scrollbar of a scroll view or list, including when the scrollbar is hidden.
- `Window::Options::border` and `PopupWindow::Options::border` let the app
  hide the system outline. Resizable custom frames now leave it to Windows
  by default. Set `Window::Border::none` to keep the previous appearance.
- `ElementWindow::set_damage_expander` lets effects include neighbouring
  pixels in a partial paint before the drawing surface opens.
- `Toggle::set_drag_travel` enables horizontal drag and flick gestures.
  Renderers can read `drag_position()` until release. Existing toggles keep
  their click and keyboard behaviour without any changes.
- `PointerEvent::timeMs` carries the message time for gestures. The field
  follows all previous fields, so positional initializers keep their meaning.
- `Window::set_synchronized_resize` controls whether to prepare content before Windows
  applies a size. `synchronized_resize()` reports the mode. `Window::group_resizes` lets
  a change through several sizes share one wait.
- `PopupWindow::show_aligned` places a point inside a popup over its anchor.
  Popup backgrounds can tint a system backdrop with an optional opacity.
- `ContextMenu` and `AutoSuggest` take a `set_vertical_padding`, and a popup presentation a
  `verticalPadding`, for space above the first row and below the last.
- `Picker::set_popup_presentation` lets a look frame the popup, set a minimum for
  default row heights and align the opening selection with the trigger.
  `Dropdown` accepts an optional maximum height. Existing explicit limits still apply.

- `Element::set_collapsed` hides a subtree without removing it or reserving layout space.
  Code can still choose in a collapsed `RadioGroup` or `List`.
- `set_flex_shrink(false)` reserves room for actions next to flexible content.
- `Text` measures and paints a retained DirectWrite label with wrapping, trimming and UI Automation.
- `Panel` paints behind its children through a callback, without subclassing `Element`.
- `Image` displays decoded pixels with DPI-aware sizing and device recovery.
- `TextBox::Options::placeholder` gives an empty field a hint outside its document.
- `controls::Progress` represents a read-only range or a busy operation without a known value.
- `Control::set_name` updates labels and automation together. `set_label_measure` lets
  a renderer supply an intrinsic size for its label.
- A top-level `Window` can be borderless, fixed or resizable. `set_frame_hit_test` gives
  Windows a drag area and a maximize button for Snap Layouts. `set_shape` clips the window
  and its input to rectangles in DIPs.
- `Window::Options` can request corners and a shadow. `Window::set_backdrop` requests
  Mica or Desktop Acrylic where Windows supports them.
- `RadioGroup` gives a set of radio buttons one selection, one Tab stop and arrow navigation.
  `Element::on_enabled_changed` observes changes to an element's own enabled flag.
- `Splitter` reports pane sizes during a drag and when it ends, and supports the keyboard
  and UI Automation RangeValue on either axis.
- `AutoSuggest` shows suggestions for a single-line `TextBox`. Answers can arrive later
  without replacing the suggestions for a newer edit. `TextBox::composing()` reports
  whether an input method is composing text.
- `TextBox::set_word_wrap` and `Options::wordWrap` choose between wrapping multiline text and
  scrolling long lines sideways. `text_services()` reports the ranges for a scrollbar.
- `TextBox::Options` takes a font weight and italics.
- `TextBox::Options::richText` keeps fonts, paragraphs, lists, tables and pictures for each
  part of the text. `rtf()` and `set_rtf` read and replace the document.
- `TextBox::on_selection_changed` reports the caret or the selection moving, however it moved.
- `TextBox::select` scrolls to the selection while another field has the keyboard, as when a
  search box steps through a document.

- `List::refresh_heights` updates a range without rebuilding the view. Lists share
  selection state across keyboard, pointer and UI Automation requests.
- Controls have independent `Command.hpp`, `Control.hpp`, `List.hpp` and `Picker.hpp`
  headers. Existing includes of `Controls.hpp` still work.
- `Lifetime` guards deferred UI work. `Accessible::announce` and `composia::announce`
  send notifications to assistive technology without changing keyboard focus.

- `List::replace_items` can restore a complete selection, keyboard row and Shift anchor together.

- `List::on_drag_started` hands a row drag to the application after releasing pointer capture.

- Lists accept `ListSelection::multiple` for extended keyboard and pointer selection and
  expose selected offscreen items to UI Automation.

- `List::visible_rows` and `on_visible_rows_changed` give the first visible row and the end of
  the visible range after layout.
- `ElementLayout::padding` insets a container's children by `layout::Insets` and adds to its
  intrinsic size.
- `HostedWindow` places a child window over a retained element: it follows layout and
  scrolling, is clipped by its ancestors, hides when clipped out or detached, is enabled
  with the element, and takes its turn in Tab order (`leave` hands the focus on).
- `Window::on_key_preview` gives key presses aimed at a window or anything inside it to
  handlers before the dialog manager and the focused control, for accelerators.
  `PointerEvent` and `KeyEvent` moved to `composia/Input.hpp`, which `Element.hpp` includes.
- `StyleTokens` adds accent foreground, hover, pressed, border, focus and disabled colors
  and a font size for renderers. `StyleTokens::from(Appearance)` derives tokens from the
  system appearance, high contrast included, for applications that follow it. `StyleScope`
  gives the controls inside it the same tokens.
- `ScrollView`, and so `List`, draws an overlay scrollbar while its content overflows: thin
  at rest, wider under the pointer, with a draggable thumb and a track that pages.
  `set_scrollbar_renderer` draws it instead, from its track, thumb and state, and
  `set_scrollbar` hides it. Elements can draw above their children (`paint_over`) and take
  pointer input before them (`claims_pointer`).
- `Element::set_tooltip`: an `ElementWindow` shows the text in a native tooltip after the
  pointer rests on the element or keyboard focus reaches it, and serves it as the UI
  Automation help text when the element has none.
- Context menu requests reach elements: `Element::on_context_menu` and
  `ElementTree::context_menu`, with `ContextMenuEvent` telling a click from the keyboard.
  `ElementWindow` routes `WM_CONTEXTMENU`, controls raise `on_context_requested`, and a list
  selects the row under a right click first. `Signal::connected` reports a subscriber.
- `Items::height` gives each list row its own height; a list without it keeps one row height.
- `Items::selectable` marks rows that cannot be selected, such as headings. The keyboard and
  the pointer can still rest on them: `List::current` is that row, `go_to` moves there as the
  arrows do, and Enter and the keyboard's context menu request act on it.
- Lists can be trees: `Items::level` and `Items::expanded` describe the rows that show, Right
  and Left open and fold rows or move to a child or the parent, and `List::on_expand` asks the
  owner to change its rows. Tree items report their level and support ExpandCollapse.
  `ElementAccessibility::level` serves the UI Automation Level property.
- `List::replace_items` changes the rows under a view that stays: it keeps the scroll position
  and selects the row the owner gives without raising a selection change.
- `Items::content` places elements over a realized row, such as a button, ahead of the row for
  the pointer. `List::index_at` finds the row at a point and `List::refresh` reads a row's
  label again and repaints it.
- `HostedVisual` places a Composition visual over a retained element: it follows layout and
  scrolling, is clipped by its ancestors, hides when clipped out or detached, and lets the
  pointer through, so applications animate content in a tree with the compositor.
- `List::set_overlay` lays a `HostedVisual` over the rows that scrolls with them, and
  `List::row_bounds` gives each row's place in it.
- `ElementWindow::snapshot` pictures an area of the tree in a sprite of its own, to animate in
  the compositor during a transition; `ElementTree::paint` can paint an area of the viewport.
- `Timer` runs a callback once or repeatedly on the dispatcher queue. It never fires after
  `stop` or its destruction, and its errors end `Application::run` like other callbacks.
- `Element::set_focus_on_press(false)` keeps a focusable element, such as a splitter, out of
  the focus a left press gives; the keyboard still reaches it.
- `Element::set_cursor` and `Cursor` give an element a pointer shape, or a protected
  `cursor_at` one per point. The window shows the shape of the element under the pointer, or
  of the one that captured it; a `TextBox` shows the I-beam.
- `ElementWindow::set_dark_tooltips` draws element tooltips in the dark style, and
  `tooltip_hwnd` reaches the tooltip window.
- Keyboard focus shows from a key press until a mouse press, as the web's focus-visible, for
  every window in a top-level window: `Window::focus_visible` and `on_focus_visible`,
  `Element::focus_visible`, and `focusVisible` in `controls::State` and `Button::State`.
  Default painters draw focus rings only then.
- `Window::Options` gives a window its style, extended style, owner and content at creation.
  `Window::center_on` centres it on another window, kept on that monitor's work area, and
  `ModalScope` disables an owner while a dialog it owns is open, unless it was disabled already.
- `TextBox` says whether it can undo or redo, takes a new style (`set_style`), raises its focus
  changes (`on_focus`), and reaches Rich Edit (`send`, `text_services`). `Options::passwordChar`
  masks a password field, keeps it off the clipboard and out of UI Automation's value, and
  `Options::maxLength` and `set_max_length` limit what the user can type.
- `ElementAccessibility::acceleratorKey`, `positionInSet` and `sizeOfSet` serve UI Automation's
  AcceleratorKey, PositionInSet and SizeOfSet, with change events. An element whose control
  type is Separator is a control element but not content.
- `Items::separator` makes rows separators: lines between groups that are never selected,
  current or chosen, which the keyboard, type-ahead and the pointer pass by and UI Automation
  sees as Separators. They are `List::separatorHeight` tall without `Items::height`, and
  `List::set_separator_renderer` draws them instead of the default line.
- `Items::checked` gives list rows a check state: UI Automation's Toggle, which chooses the row,
  and `State::checked` for renderers. The list reads it again after each choice and at `refresh`.
- `Items::accelerator` gives list rows a shortcut, UI Automation's AcceleratorKey, for the row
  renderer to draw.
- `Items::staysOpen` keeps a menu or dropdown open when the row is chosen, for options that
  toggle in place.
- `ListRole::menu` makes a `List` a Menu of MenuItems to UI Automation, for menus an application
  shows itself; `List::role` reports it. One click chooses a menu's row, and its rows neither
  expose ExpandCollapse nor open or fold with Left and Right.
- `ScrollView::on_scroll` reports a scroll view's offset, limit and viewport length after each
  layout that changed them, however the view moved.
- `labeledBy`, `describedBy` and `controllerFor` can name an element in another window of the
  application, such as a popup's list; they were dropped before.
- A `Dropdown` or `Menu` with no `PopupHost` above it shows its list in a `PopupWindow` below the
  trigger, as wide as it, while the trigger keeps the keyboard; `Picker::popup_window` reaches it.
- `ContextMenu` shows a menu of commands at a point in a `PopupWindow` that takes the keyboard,
  for a context menu request; a choice closes it before its command runs.
- List rows report their place among the list's rows, or among their siblings in a tree, with
  separators left out, as UI Automation's PositionInSet and SizeOfSet.
- `ElementWindow::takes_focus`, overridden to return false, keeps a window out of the keyboard
  focus, as a popup that leaves it with its owner: presses focus neither the window nor its
  elements, and `focus_element` refuses.
- `PopupWindow`, an `ElementWindow` owned by another window's top-level window, shows its content
  at a screen point or below a rectangle, flipped and shortened to stay on the work area and sized
  at that monitor's DPI. It takes the keyboard, keeping its owner's title bar active, or leaves it
  with the owner; it closes on Escape, `WM_CANCELMODE`, deactivation, the owner minimizing or
  closing, and with the popup that owns it, reporting why through `on_closed`; and a menu popup
  raises UI Automation's MenuOpened and MenuClosed. A press or the wheel outside it closes it,
  a press on the rectangle it was shown below closes it without reaching anything (or reaches the
  button there, which `closed_by_anchor_press` tells why), and so does its owner moving,
  deactivating, being disabled or entering a modal state.
- `Application::retire` destroys a window at once, or as soon as it has finished handling the
  message it is in (a modal loop one of its handlers ran included); `Window::dispatching` says
  whether it is in one. `Application::close()` throws `std::logic_error`
  while a retired window is still handling a message.
- `ElementLayout::crossAlign` and `mainAlign` align a stack's or flex container's children
  across and along its axis (`layout::Align`), and `Element::set_align` aligns one child.
  `ElementLayout` compares with `==`.
- `GraphicsDevice::software()`, `GraphicsDevice::adapters_changed_event()`, and
  `GraphicsDevice::try_recover_hardware()` report software rendering and let
  `Application::run()` recover to hardware on DXGI adapter changes after an
  automatic software fallback.
- `Element::scroll_into_view()` scrolls ancestor scroll containers minimally to
  show an element, and `Element::contains_focus()` reports whether an element or
  any descendant holds tree focus. Derived elements can also use protected
  `Element::focus_revision()` and `Element::relayout_on_focus_exit()`.
- `ScrollView::scrollbar_gutter()` is now public so callers outside `List` can
  query the pointer strip claimed by an active scrollbar.
- `ElementProvider` now implements UI Automation `ISelectionProvider2`
  (`SelectionPattern2`) and `IItemContainerProvider` (`ItemContainerPattern`).
  `ElementAccessibility::Selection` adds optional `count` and `item` callbacks
  to answer Selection2 without materializing every selected peer,
  `ElementAccessibility` adds optional `findItem`, and `List` supplies both
  without realizing offscreen rows.
- Protected `Element::accepts_ime()` and `Element::update_ime()` let elements
  opt in to the Windows input method while focused. Editable non-password
  `TextBox` controls opt in automatically.
- Protected `Element::pointer_moved()` and `Element::pointer_superseded()` report
  whether the currently dispatched pointer move changed viewport position and
  whether a nested pointer dispatch or leave superseded the event's hover state.
- `Slider::set_track_inset()` and `Slider::track_inset()` let custom inset
  renderers map endpoint thumb presses directly to minimum and maximum without
  shifting the value.

### Changed

- Shift with the vertical mouse wheel (`MK_SHIFT` without `MK_CONTROL`) now
  scrolls horizontal scroll containers instead of vertical ones.
- Restoring the previously focused element when an `ElementWindow` regains
  activation no longer scrolls ancestor views, so clicking into an inactive
  scrolled window does not jump before the press lands.
- `composia/List.hpp` no longer includes `<composia/ElementAccessibility.hpp>`
  or `<windows.h>`, and `composia/Controls.hpp` no longer includes
  `<composia/ElementAccessibility.hpp>` transitively. Code inspecting
  `ElementAccessibility` descriptors should include `<composia/ElementAccessibility.hpp>`
  directly.
- Resizable top-level windows created with `Window::Content::composition`, including ordinary
  `ElementWindow` instances, now [synchronize resizing by default](docs/resizing.md#keep-the-content-with-the-edge-of-the-window).
  Move layout from `WM_SIZE` to `on_resize` and drawing from `WM_PAINT` to `on_paint`.
  In those callbacks, read `client_bounds()` or `client_pixels()`. `GetClientRect` can
  still give the previous size. Call `set_synchronized_resize(false)` for the old timing.
- When the canvas is the only visual under a shared top-level root, it fits the
  window between synchronized paints during a drag. Read `CompositionWindowTarget::logical_size()`
  for its prepared size in DIPs. The root and canvas use relative sizing in this mode.
- The native examples are now Clock and Lens. Clock uses UI alone. Lens
  also uses Controls. The first window fits in the README.
- The editor has moved to its own repository, BeEditor.
- The map viewer and its tests have moved to the Atlas repository.
- The clock example has hands, laps and an alarm beside its timer, and Composition draws the
  parts that move. Running times carry on while it is closed.
- The lens example follows the pointer across monitors, measures in pixels, saves frames as
  PNG and exports the colors it keeps.
- A list with `Items::level` counts siblings when UI Automation or an application asks for
  a row's position or set size. Use `Element::position_in_set()` to read both. Such rows
  leave the two fields in `ElementAccessibility` at zero.
- `Element::set_scroll_offset`, `scroll_offset`, `scroll_limit` and the offset and limit
  in `ScrollView::ScrollPosition` now use `double`. Small wheel steps and presses near row
  edges keep their precision in long lists. Whole-list overlays and `row_bounds()` still use
  single-precision document coordinates.
- Hover enters from parent to child and leaves from child to parent. An input
  handler can remove its own element without leaving an ancestor hovered.
- Disconnecting a signal releases its callback as soon as running calls return.
  Objects captured by the callback may now be destroyed during disconnect.

- After each layout the tree hovers the element under the pointer's resting place, so content
  that appears, goes or moves under a still pointer (replaced rows, scrolling) is hovered
  without the pointer moving.
- The wheel scrolls as many 16-DIP lines per detent as Windows is set to (`PointerEvent::wheelLines`),
  or a viewport's length (`wheelPages`), instead of a fixed 48 DIPs.
- A focus move requested from a layout hook waits until layout settles, and layout hooks can
  cause at most 16 passes in one update.
- The tooltip's pause and a `TextBox`'s timers use `Timer`, so none of Composia's `WM_TIMER`
  messages reach a window procedure, and a text box's timers work without the focus.
- A whole-surface draw clips to its surface too, since the surface may share an atlas.
- A list ignores Enter and Space while they repeat, so a key held down chooses once.
- Type-ahead passes rows whose command is disabled, as the arrows do.
- A menu raises `on_selection` for every choice, the same row again included; a dropdown still
  raises it only when its value changes.

- A control without tokens of its own passes its renderer those of the nearest ancestor
  control or `StyleScope` with tokens, and `StyleTokens{}` only when there are none.
  `Control::set_tokens` and `Picker::set_popup_tokens` take `std::optional<StyleTokens>`,
  where `nullopt` inherits again, and `Control::tokens()` returns the resolved tokens by
  value; `own_tokens()` returns what was set.

### Fixed

- `TextBox` no longer consumes the Menu key (`VK_APPS`), letting `DefWindowProc`
  synthesize `WM_CONTEXTMENU`, and right-clicking a `TextBox` now focuses it
  without scrolling ancestor containers and moves the caret to the clicked
  position when outside an existing selection.
- `ElementWindow` UI Automation now implements `IRawElementProviderHwndOverride`
  so visible `HostedWindow` children (native controls and child panes) appear at
  their logical retained-tree position instead of jumping to the front of the
  window, and `HostedWindow` now reconciles against the child window's rectangle
  in the host's client coordinates (preserving settled sizes of self-sizing
  controls such as `COMBOBOX` and integral-height `LISTBOX`) so externally moved
  windows return on the next layout.
- `ContextMenu` now honors `Items::staysOpen` for rows that toggle in place
  (matching `Menu` and `Dropdown`).
- Unowned top-level `Window::Frame::borderless` windows now include
  `WS_MINIMIZEBOX | WS_SYSMENU` so clicking their taskbar button can minimize
  them without adding a caption or sizing border.
- `Image` now uses `D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC` when shrinking
  below its physical pixel dimensions to avoid downscale aliasing.
- Focusing on a left press no longer scrolls ancestor scroll containers, and
  Tab focus, `ElementTree::focus()`, and `Element::scroll_into_view()` leave
  the scroll offset unchanged when the viewport already lies inside an element
  longer than it, so clicks inside a tall `RadioGroup` or `List` inside a
  `ScrollView` no longer jump away before release.
- Arrow keys in `RadioGroup` now scroll the newly selected option into view
  (unless an `on_selection` handler moves focus elsewhere).
- `ElementWindow` now disables its Windows IME context (`ImmAssociateContextEx`)
  whenever focus is outside an element that accepts IME input (including buttons,
  lists, read-only or password `TextBox` controls, and unfocused windows), so
  single-key shortcuts and type-ahead receive virtual keys under CJK input methods
  (as a trade-off, `List` type-ahead does not use IME composition). Custom 0.3
  text editors built on `Element::on_text_input` should override
  `Element::accepts_ime()` to keep IME enabled.
- `List` with `ListRole::menu` now tracks real pointer movement into the active
  row and selection highlight (raising `on_selection` as selectable rows are
  crossed, while ignoring the initial synthetic move at a resting cursor, wheel
  scrolling, and redundant same-position moves), and supports press-drag-release
  across visible, uncovered menu items. Hiding a `Window` now clears hover
  tracking so reused popups do not retain stale hover state across showings.
- Offscreen `List` virtual UI Automation items now return `S_OK` with empty values
  for unhandled properties (instead of `UIA_E_ELEMENTNOTAVAILABLE`), and expose
  `FrameworkId`, `PositionInSet`, `SizeOfSet`, `Level`, `AcceleratorKey`,
  menu/separator control types, and selectable-gated `SelectionItem` state from the
  model.
- `List` now keeps rows whose `Items::content` contains focus realized across
  offscreen scrolls and transfers focus back to the list on keyboard navigation
  and type-ahead so arrow keys, typing, and scrolling no longer drop keyboard
  focus or leave keys targeting an offscreen row control.
- Unmodified Space during an active `List` or `Picker` type-ahead search now
  extends the prefix instead of activating, toggling, or opening the popup;
  navigation keys, pointer presses, focus changes, and popup dismissal clear
  the prefix, and reentrant label/prefix callbacks cannot corrupt an active scan.
- `ElementWindow` now reassembles UTF-16 surrogate pairs on `WM_CHAR`, supports
  `WM_UNICHAR`, and drops `0x7F` (Ctrl+Backspace) and unpaired surrogates before
  calling `Element::on_text_input()`.
- `Window::center_on()` now centers on the owner's monitor work area when the
  owner is minimized and recenters once if moving across monitors triggers a
  DPI change.
- Maximized custom-frame windows (`extended`, `resizable_borderless`, and
  `borderless`) now set the `NonRudeHWND` window property while maximized (and
  clear it on restore, full screen, or destroy without removing application-managed
  values) so Windows does not classify them as full-screen windows over an
  auto-hide taskbar.
- `PopupWindow::show_below()` and `show_aligned()` now pick the anchor's
  monitor with `MonitorFromRect` (updating work area, DPI, and `owner_area`
  together), avoiding the wrong monitor on anchors flush with a monitor edge.
- `ElementWindow` tooltips now move to the target monitor for its DPI and clamp
  their position in `TTN_SHOW` before the tooltip window becomes visible, so
  edge tooltips open inside the work area instead of flashing off-screen first.
- `Application::run()` now watches DXGI adapter changes when hardware device
  creation falls back to software rendering (unless `forceWarp` is set) and
  switches back to hardware only when a real hardware adapter succeeds, leaving
  existing surfaces untouched otherwise.
- `ElementWindow::snapshot()` now uses `CompositionStretch::Fill`, sizes its
  sprite from the whole-pixel surface size divided by window scale (preserving
  1:1 surface pixels at fractional sizes), and absorbs float32 round-trip noise
  so whole-window `client_bounds()` snapshots do not add an extra pixel. Callers
  reusing the snapshot brush should size their visual to `sprite.Size()`.
- `TextBox::paint()` now fills its background with `D2D1_ANTIALIAS_MODE_ALIASED`
  (restoring the previous antialias mode afterwards), avoiding blended hairline
  seams on fractional-DPI boundaries.
- `Window::window_proc` now reports each new callback exception to `Application`
  rather than repeating a window's earlier handled error, and `Window::center_on`
  isolates prior errors and guards against retirement during `SetWindowPos`.
- Tabbing out of a `HostedWindow` now holds the element alive and defers parent
  window retirement across `leave()`, and forwards escaping exceptions to
  `Application::run()`. Direct `ElementTree`, `ElementWindow::focus_element`,
  `ElementWindow::snapshot`, and UIA `ElementProviderFromPoint` calls also defer
  `Application::retire()` until they return.
- `ElementWindow` and `ElementTree` now cancel pending focus and reject further
  pointer, focus, key, and context-menu routing once `release_window()` detaches
  a closed host window, check window liveness in `snapshot`, complete deferred
  `focus_element` requests once layout settles (skipping deferred focus when
  layout hits the pass limit), and hide active tooltips when their source element
  is destroyed without starting another tooltip under an unmoved pointer.
- Mouse wheel input over a disabled element now bubbles from its nearest enabled
  ancestor, and `Element` accessibility key handling consumes held Enter and
  Space repeats for `invoke` and selection toggling (falling through to `invoke`
  on Space when no selection container owns the item).
- Shared top-level `CompositionWindowTarget` teardown no longer detaches the
  target's root visual from its internal parent, avoiding caught `E_INVALIDARG`
  failures and ensuring `target_.Close()` runs.
- `ScrollView` (and `List`) hover and scrollbar transitions now invalidate only
  the scrollbar gutter rather than the entire viewport when no background,
  overlay or custom scrollbar renderer is installed.
- Child mutations and measurement changes inside `ElementLayout::Kind::canvas`
  containers no longer re-measure ancestor layouts (a `Kind::canvas` subclass
  whose `measure_content` depends on its children should call
  `invalidate_measure()` explicitly); UI Automation structure change events
  coalesce per update and flush before focus or menu events, and
  offscreen-to-offscreen peers skip redundant `BoundingRectangle` notifications
  until returning onscreen.
- Wrapped `Text` caches its last measured width so same-width relayouts avoid
  redundant DirectWrite re-shaping and alignment changes.
- `Signal::emit` prunes disconnected slots before dispatch so disconnecting back
  to one listener immediately restores the zero-allocation single-listener path.
- `Element::draw` threads the base transform and active clip down the tree to
  avoid redundant Direct2D `GetTransform` and non-narrowing clip pushes.
- Disconnecting `Window::on_key_preview` or `Window::on_key_unhandled` now
  releases captured objects once active callbacks return, matching `Signal`.
- `Picker::set_popup_tokens` and `Picker::open_window` now style the popup
  window frame, background and dark mode from the popup's tokens, and match
  fractional-DPI anchor hit-testing when dismissing on the trigger edge.
- `Image` now drops its Direct2D bitmap when detached or when the graphics
  device is recreated, so detached, collapsed or offscreen images no longer pin
  a replaced `ID2D1Device`.
- Pressing Left in a tree `List` now skips shallower separators to reach the
  enclosing parent instead of stalling on the separator.
- `Window::set_minimum_size` and `Window::center_on` reject destroyed windows
  with `ERROR_INVALID_WINDOW_HANDLE`, `Button::paint_default` applies monitor
  text smoothing via `clear_opaque`, `TextBox` releases its caret blink timer on
  deactivation, `HostedWindow` rejects wrapping the same HWND twice, and
  `ElementWindow` clamps tracked tooltips to the monitor work area.
- `composia-controls` disables compiler extensions to match `Composia::UI`, and
  `composia.manifest` uses the neutral `Composia.Application` identity.
- Constructing a `Window` after `Application::close()`, or failing after
  `CreateWindowExW`, no longer dispatches `WM_DESTROY` into destroyed window
  members during constructor unwinding.
- `List::index_at` and row height updates in a variable-height list no longer
  step past the last row when floating-point rounding reaches the total height
  during a row animation.
- Collapsing a hovered element during `on_layout_updated`, or nested movement
  or unrelated button input during a release, no longer drops a pointer release
  for an element holding capture; other nested pointer input during layout,
  hover or focus callbacks supersedes the outer event without duplicating or
  misrouting a release.
- `ElementTree::focus(nullptr)` during `on_layout_updated` now cancels an
  earlier layout hook's deferred focus request.
- Padding now keeps scrolling content inside its viewport. Paging, hit testing and
  context menus use the same inset as the rows.
- Clicking a dropdown row that stays open now raises one choice per click.
  For a row that closes the popup, the choice follows dismissal as it does with Enter.
- Commands and timers preserve the state of mutable callbacks between calls.
- UI Automation providers held across a collapse can no longer navigate to
  children or siblings in the hidden subtree. Parent navigation still works.
- Resizing one window could leave its contents in another window after a partial
  repaint. `CompositionWindowTarget` now replaces the drawing surface when the
  pixel size changes. Use `brush()` for a stable reference or reacquire `surface()`
  after a resize.
- A resizable custom frame kept its resize edges after the application removed `WS_THICKFRAME`
  for full screen, and they took the pointer at the edges of the screen.
- Entering full screen directly from a maximized resizable custom frame could leave
  the client clipped to the work area even after removing `WS_OVERLAPPEDWINDOW`.
- Tab started over from the top of the window after the focused element, or a native field in a
  `HostedWindow`, had been disabled, collapsed, removed or clipped away. It now goes on from
  where the element was. The window no longer focuses another element in place of the field.
- A popup below a rectangle or an element that lies above or below the monitor's work area was
  placed off the screen as well.
- A `Slider` had already stopped counting as pressed when `on_change` reported where the button went
  up. It now stays pressed through that step too, so `state().pressed` tells every step of a drag.
- A focused list without a current row left Space and Enter to the elements around it.
- An open dropdown or menu button left letters and other keys that it did not use at once to the
  elements around it. It now handles every key without Ctrl or Alt except Tab, the function keys and
  those for media, volume and the browser.
- Holding Space or Enter down on a windowed `Button` went on to default processing.
- A `TextBox` handled only the keys that Rich Edit uses at once. It now also handles those that
  type or edit but come as a character, such as Ctrl+C, and those that find nothing to change, so
  that they no longer reach the elements around it.
- A popup that a handler showed again while it closed ignored `close`, and presses outside it, until
  the handlers were through.
- A dropdown opened with a key showed no focus cue in its popup window until something repainted
  the row. One whose rows could not be drawn stayed on the screen, though it did not count as open.
- A `ContextMenu` that a handler closed, showed again or released while it was opening went on
  with the first showing.
- A hover or focus handler that changed the layout, called at the end of an update, could leave
  the change waiting for the next update. The tree now asks for one. If hover handlers keep
  changing the layout, the hover of a still pointer waits for the next pointer event.
- An `ElementWindow` that was activated again gave the focus to its first tab stop if nothing had
  had it, or if what had it was gone, so that Space pressed a button the user had not chosen.
  Nothing has the focus then. Call `focus_element` where one element should have it.
- A handler of the layout can close its own window. The update, the resize or the paint that ran
  the layout went on with a window that was gone, and reported an error.
- Keyboard entry gives a multiple-selection list a current row without changing selection.
  Upward navigation shows the separator above a group when it fits with the first item.

- A partial repaint after a commit could show a virtual surface's tiles outside the repainted
  area. A virtual surface draw now flushes its Direct2D commands before ending the update.
- An `ElementWindow` lays its tree out before opening its surface to paint or take a snapshot.
  A layout hook that drew a surface of its own, while layout was still pending at a paint,
  failed (only one surface can be drawn at a time) and left the window's update uncleared,
  so it showed other surfaces' pixels. `ElementTree::paint` also clears the update before
  laying out, so a hook that throws leaves it transparent.
- A window could show a virtual surface's tiles (a list's rows) in place of its own content
  after a partial repaint that followed a `VirtualSurface` update in the same uncommitted
  batch, which Composition was seen to do once a `BeginDraw` had failed. As a safeguard,
  `CompositionWindowTarget` repaints whole surfaces until the next commit;
  `GraphicsDevice::virtual_update_pending` reports when that applies.
- A dropdown or menu no longer chooses a row that cannot be selected, such as a heading, when
  the keyboard or the pointer rests on it; the popup stays open.
- A window letting go of its tree leaves the focus alone, so a hosted window that hides as it
  detaches cannot send the focus through detached elements.
- A `TextBox` that leaves the tree and comes back keeps its UI Automation provider, which Rich
  Edit would not make a second time.

## 0.3.0 (2026-11-20)

The 0.3.0 release was reissued to restore the editor's File and Edit menu bar
and fix the flicker between the arrow and I-beam when moving over a retained `TextBox`.
If you downloaded the first build (`d2d5830`), download the updated ZIP and
verify it against the new `SHA256SUMS`. The updated overlay is `0.3.0#1`.

The first release as a library: the demos moved to the `demo` branch, every public API is
documented and tested, and the package can be installed or added to another build.

`Element`, `ElementTree`, and `ElementWindow` add retained custom-drawn UI on one
surface, with nested stack, flex, grid and scroll layout, routed pointer and keyboard
events, focus traversal, clipping, z order and partial repaints.

`TextBox` adds windowless Rich Edit to the retained tree. Single-line and multiline
editors share the surface with other elements and expose UI Automation Text and Value
patterns. Applications can supply a painter for the field, text and caret.

Retained elements can expose nested UI Automation fragments with names, roles, states
and relationships. Invoke, Value, RangeValue, Selection, SelectionItem, Scroll and Text
share the retained tree's focus and geometry. Disabled ancestors govern interaction
through the keyboard, pointer and automation.

The optional `Composia::Controls` target adds lookless controls, command bindings,
fixed-height virtual lists and in-surface popups. Retained fragments can now expose
the Toggle and ExpandCollapse patterns.

The [UTF-8 editor](https://github.com/BehroozRezvani/Composia/tree/v0.3.0/examples/editor) provides a complete document
workflow. This release adds a vcpkg overlay, Debug and Release SDK packaging,
a [compatibility policy](docs/releases.md), and a reproducible
[comparison with Direct2D and GDI](benchmarks/README.md).

### Upgrading from 0.2.0

0.3.0 is not source compatible with 0.2.0. Rebuild everything that links Composia, require
`find_package(Composia 0.3)`, and make these changes:

- `Button::enabled(bool)` becomes `set_enabled(bool)`, and `Button::accessibility_provider()`
  becomes `automation_provider()`, both inherited from `Window`; `enabled()` is unchanged.
- `Window::native_window()` is gone; use `hwnd()`.
- `animations::bob` and `animations::pulse` are gone; start the keyframe animation directly,
  as `examples/gpu` does for its pulse.
- spdlog is no longer used. Composia's diagnostic events go to `OutputDebugString` unless
  `set_log_handler` routes them elsewhere; forward them to spdlog from that handler if you
  relied on its default logger.
- `COMPOSIA_BUILD_DEMO` is now `COMPOSIA_BUILD_EXAMPLES`. The application manifest is
  `resources/composia.manifest`, available to CMake as `COMPOSIA_MANIFEST`.

### Added

- `Window` tracks pointer hover and capture, focus and its restoration on activation, and
  the enabled state including ancestors, with virtual hooks and signals
  (`on_hover_changed`, `on_focus_changed`, `on_enabled_changed`, `on_pointer_capture_lost`,
  `on_destroy`). It invalidates DIP rectangles (`invalidate(layout::Rect)`, `paint_rect()`),
  routes child-control notifications (`NotificationHandler`, `set_notification_handler`),
  answers `WM_NEXTDLGCTL` like a dialog, and serves a UI Automation provider
  (`set_automation_provider`).
- `CompositionWindowTarget::render` paints a window in one call and, inside `on_paint`,
  updates only the invalidated area. `ScopedSurfaceDraw` clips to its update rectangle and
  reports it (`update_bounds()`), and hands out scope-owned brushes (`solid_brush`).
- `Accessible`: a UI Automation element for any window, with the Invoke and Value patterns.
- `NativeControl`: standard Win32 controls hosted with DIP bounds, DPI-aware fonts, colors,
  and notifications.
- `SwapChainSurface`: Direct3D 11 frames in the visual tree on Windows 10 and later.
- `TextLayout` takes a font family and a locale and measures text (`metrics()`).
- `Appearance` reports the system's dark mode, high contrast, accent color, text scale,
  animation setting, and system colors. `Application::appearance()` holds it; when Windows
  reports a change, every window's `on_appearance_changed` runs, every window is
  invalidated, and `Application::on_appearance_changed` subscribers run.
- `Window::set_dark_title_bar` draws a top-level window's frame dark or light.
- `Button` takes a painter that draws it from its state (`Button::State`), with
  `set_painter`, `set_label`, `label()`, and `pressed()`. `Button::paint_default` is the look
  without a painter.
- `set_log_handler` and `LogLevel` in `composia/Log.hpp`.
- `composia/Version.hpp`, generated from the project version.
- The package installs the application manifest and defines `COMPOSIA_MANIFEST`.
- CMake options `COMPOSIA_INSTALL`, `COMPOSIA_WARNINGS_AS_ERRORS`, and `COMPOSIA_COVERAGE`,
  and a `coverage` preset.
- Examples: `hello`, `inputs`, and `gpu`.

### Changed

- `Window` handles more messages after `on_message`: `WM_GETOBJECT` with an automation
  provider; `WM_COMMAND`, `WM_NOTIFY`, `WM_CTLCOLOR*`, `WM_DRAWITEM`, `WM_HSCROLL`, and
  `WM_VSCROLL` from controls with a notification handler; `WM_NEXTDLGCTL`; and
  `WM_ACTIVATE` on a top-level window, which returns the focus to the window that last had
  it. An `on_message` override that returns a result still takes precedence.
- `on_enabled` also reports changes caused by an ancestor, so a disabled owner window
  disables and redraws its Composia controls.
- `hovered()` follows the pointer position while the window has captured it.
- `Button` no longer has a fixed dark look. Without a painter it is a flat button in the
  system's light, dark, or high contrast colors, with a 14 point Segoe UI label; give it a
  painter for any other look, as `examples/inputs` does. It draws with scope-owned brushes
  instead of caching them across frames.
- Inside another build (`add_subdirectory` or FetchContent), Composia uses that build's
  runtime library, does not use `/WX`, and builds no tests, examples, or install rules.
- Debug libraries are named `composiad.lib` and embed their debug information.
- Every public header documents what each function does, throws, and requires.

### Removed

- The texture studio, virtual atlas, mail client, and composition demos, now on the `demo`
  branch with the UI builder.
- The spdlog, fmt, and DirectX Toolkit dependencies; vcpkg supplies only WIL and C++/WinRT.
- `Button::enabled(bool)`, `Button::enabled()`, `Button::accessibility_provider()`,
  `Window::native_window()`, `animations::bob`, and `animations::pulse`.

### Fixed

- Creating an `Application` after an earlier one on the same thread had been destroyed
  crashed: C++/WinRT's cached activation factories outlived the COM servers they came from.
- The installed library carried the tests' failure-injection hooks whenever the tests were
  built.
- Failures while shutting down an application or closing a capture went to
  `OutputDebugString` directly instead of through the log handler.

## 0.2.0

Accessible buttons, keyboard navigation, and DIP layout; cached text and brushes with
coalesced redraws; direct Direct3D texture composition, Windows Graphics Capture, and sparse
virtual surfaces; installable package and Windows CI.
