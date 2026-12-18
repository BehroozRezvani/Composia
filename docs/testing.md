# Testing Composia

Composia's tests drive the real platform: real HWNDs, the real compositor, and Direct3D on
both a hardware device and WARP. Where a result is visible, they read back pixels: from a
drawing surface, from a captured frame of a window's visual tree, or from a hosted control
through `PrintWindow`. They use only the public API, except where the test library injects
failures or a stand-in system appearance (see [Test hooks](#test-hooks)).

## Running the tests

```powershell
.\scripts\build.ps1 -Preset release -Test               # everything
.\scripts\build.ps1 -Preset release -Test -TestLabel core  # no windows needed
.\scripts\build.ps1 -Preset asan -Test -TestLabel core     # AddressSanitizer
```

or, from an x64 Visual Studio developer shell, `ctest --preset release`. Each test
executable in `out/build/<preset>/tests` also runs alone, with a scenario name and an
optional `--warp` for the WARP software device:

```powershell
.\out\build\release\tests\composia-foundation-tests.exe native --warp
```

Tests labeled `core` need no desktop. Tests labeled `desktop` open windows, so they need an
interactive session and run one at a time. To keep test windows off your screen, create
a private desktop with `CreateDesktop` and start CTest with `STARTUPINFO.lpDesktop`
set to its name. The build script uses the caller's desktop. Capture cases skip on
an inactive desktop. CTest reports exit code 77 as a skip. It keeps output in
`out/build/<preset>/Testing/Temporary/LastTest.log`, and `build.ps1 -Test` also writes JUnit
results to `out/build/<preset>/test-results-*.xml`.

The `asan` preset instruments standalone tests with clang-cl and places its matching
runtime DLL beside them. Use the static CRT. The preset leaves out examples, their
tests, package consumers and installation. It disables stack-use-after-return
instrumentation for Windows exception handling. The `stress-lifetime` scenario exercises
100,000 elements, a million signal emissions and 10,000 list replacements with a fixed
random seed. Run it under ASan to check destruction during dispatch.

The test build also compiles every public header on its own, twice, so a header that is not
self-contained, or lacks an include guard, fails the build.

## Screen-reader and inspection tests

The optional `accessibility-tools` test starts a retained preferences panel, portable NVDA
and the Windows SDK's AccCheckConsole on a new, inactive Win32 desktop. The panel has one
HWND. An NVDA global plugin reads the virtual controls through NVDA's UI Automation adapter
and checks its generated English speech for the slider, list, selection and button. It also
reads the textbox through NVDA's text navigation interface.

The plugin posts Tab messages only to the panel. After each Tab it finds the focused
descendant and checks NVDA's generated description, including selection and position
in the list. It invokes Apply with UI Automation's automatic focus change disabled.
NVDA's notification handler must receive the completion text and activity ID while
Device 2 still has keyboard focus. The desktop is inactive and NVDA uses a temporary
profile with a silent synthesizer. Foreground focus events and audible announcements
still need a manual check.
AccCheckConsole independently checks names, roles and tree depth.
With `Composia::Controls` enabled, `accessibility-playback` checks NVDA's announcements
for the custom dropdown, its selected option, the toggle and the slider.

With Python 3, a portable copy of NVDA and the Windows SDK Accessibility Checker installed,
configure their paths in the test build and run the external check.

```powershell
cmake --preset release `
  '-DCOMPOSIA_TEST_NVDA=C:/tools/nvda/nvda_noUIAccess.exe' `
  '-DCOMPOSIA_TEST_ACCCHECK=C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64/AccChecker/AccCheckConsole.exe'
cmake --build out/build/release
ctest --test-dir out/build/release -R '^accessibility-(tools|playback)$' --output-on-failure
```

The core selection tests and the UI Automation client tests run independently of the external tools.

## What the tests check

Tests are named `<area>-<scenario>`; a `-warp` suffix runs the same scenario on WARP.

| Tests | Check |
| --- | --- |
| `element-layout`, `element-routing`, `element-damage` | Nested measurement and resizing, z order, clipping, reentrant event routing, focus, dirty bounds, and cached scrolling through 2,048 rows |
| `element-window-*` | Tree and HWND release before and after the first commit, surface pixel readback after partial paint, translation, reordering and device recovery, mouse input and Tab traversal into a native EDIT |
| `element-accessibility-*` | UIA navigation across drawn controls and textboxes, relationships, selection rules, range events, scroll, hit-testing, painted keyboard focus and stale provider references |
| `controls-behaviour`, `controls-popup`, `controls-virtualization` | Command availability, pointer capture, keyboard selection, popup lifetime, and bounded realization and label reads when jumping across a million rows |
| `clock-timing` | Countdown limits, lap navigation, DPI layout and the floating clock |
| `editor-document` | UTF-8 file round trips, native menus, search and replacement, zoom and undo |
| `atlas-navigation` | Mercator bounds, floating controls, zoom at the pointer, search, bookmarks, stops and graphics recovery |
| `atlas-tiles` | An in-memory PNG source exercises worker handoff, viewport replacement, decoding, repaint and closing the window. Neither Atlas scenario contacts a tile service. |
| `lens-inspect`, `lens-capture` | Color conversion, shader output, pixel sampling and live capture of the test window |
| `controls-interaction` | The playback fixture's rendered pixels before and after popup dismissal, native capture cancellation, and a UI Automation client expanding the dropdown, selecting a row and toggling mute |
| `text-box-editing`, `text-box-rendering` | Unicode typing and undo, double-click selection, wrap and scroll geometry, partial pixel updates, a custom painter, device recovery and reattachment |
| `text-box-composition`, `text-box-clipboard`, `text-box-accessibility` | TSF preedit and commit in the focused field, clipboard operations in an isolated window station, and an independent UI Automation client using Text and Value patterns |
| `text-box-automation-ranges`, `text-box-accessibility-moved` | Live ranges, mixed-direction attribute searches, joined emoji, focusability, and stale ranges after reattachment |
| `element-accessibility-inspect` | UI Automation relationships, actions and property notifications, including overlapping editor and group subscriptions |
| `core-signal`, `core-layout`, `core-text` | Signal connection lifetimes, nested and reentrant emission, and failing subscribers; stack layout, shortening, and invalid input; text measurement, wrapping, font family, weight, and locale, and invalid arguments |
| `application-*` | Device replacement that fails at each step and changes nothing; repeated recovery and its notifications; a persistent device loss; applications one after another on a thread, also after a failed start; the fallback to WARP; shutdown ordering; posted callback errors; calls from another thread |
| `appearance-*` | `Appearance::current()` against the system's settings; changes reaching every window and subscriber, only when the appearance changed and only through top-level windows, with errors reported; the dark title bar; what a `Button` painter receives, `set_painter`, and `set_label`; and the default look's pixels in light, dark, and high contrast, pressed and not |
| `window-*` | Destroyed windows and parents rejecting every operation; several top-level windows; errors from a secondary window; the `WM_QUIT` exit code; a handler's error kept for `rethrow_callback_error` |
| `smoke-lifecycle` | A window's first paint, coalesced resizes, drawing scopes unwound by exceptions, DPI sizing, minimize and restore, device loss while drawing and while idle, and a composition animation that completes without a render loop |
| `foundation-pointer` | DIP conversions; hover, including during capture; capture released, taken, cancelled, and released on destroy; the hover and capture hooks and signals, also on a plain `Window` |
| `foundation-focus` | Focus and enabled notifications; an ancestor's enabled state reaching every descendant; focus restored after activation and after minimize and restore |
| `foundation-render` | `CompositionWindowTarget::render`: sizing, the minimized skip, device replacement, the device-loss retry, scope-owned brushes, rejected windows, the area of partial repaints, and full repaints after a resize or a device replacement; the log handler |
| `foundation-partial` | Composited pixels after partial repaints, inside and outside the repainted areas |
| `foundation-commit` | Composition changes presented during busy input without pumping the dispatcher |
| `pane-*` | Shared pane setup, clipping, stacking, lifetime and DPI; nested updates, pending paints, recovery and errors; whole-window resize captures with a buffered EDIT and a hovered Button. See the [resize contract](resizing.md#regression-coverage) |
| `foundation-swapchain` | Composited pixels of a `SwapChainSurface` after a present, a resize, a device replacement, and a device loss during `present`, retained frames and invalid arguments |
| `foundation-swapchain-resize` | Same-size and changed-size device recovery and failed rebuilds without screen capture |
| `foundation-accessible` | An `Accessible`'s properties, focus and enabled reporting, `WM_GETOBJECT`, patterns, Invoke and Value actions marshalled to the UI thread, a read-only value, missing arguments, duplicates, and the element after its window is gone |
| `foundation-native` | Hosted EDIT, multiline EDIT, check box, push button, combo box, and list view: placement, text, notifications to every subscriber, fonts at the DPI, colors and the pixels they produce, visual styles, owner-draw and scroll routing, enabled and visible state, Tab through the dialog loop and out of a multiline EDIT, construction errors, and destruction with the parent |
| `interaction-input`, `interaction-accessibility` | `Button` activation by pointer, Space, and Enter, with cancellation; a UI Automation client in another apartment finding and invoking a `Button` |
| `dpi-monitors`, `dpi-messages` | A window moved across every monitor, with child and composition sizes at each DPI; `WM_DPICHANGED` and `WM_DPICHANGED_AFTERPARENT` handling |
| `surface-pixels` | The target's visual tree, and drawn pixels, text, and atlas offsets at 96 to 192 DPI, before and after a device replacement |
| `animation-helpers` | The helpers' visuals, a sprite kept centered as its parent resizes, and an offset change that animates rather than jumps, through composited pixels |
| `virtual-*` | Bounded caching across 80 distant viewports, pixels after trimming, tile reuse and invalidation, paint failures, resize, device replacement, the largest extent, partial updates at five DPIs, retained pixels on an ordinary surface after committed tile updates, and invalid arguments |
| `texture-surface` | Composition textures, where the system supports them |
| `capture-window`, `capture-monitor` | `ScreenCapture` of an owned window and its monitor: changing pixels, a target resize, device replacement, close and restart, and the target closing |
| `package-consumer` | A relocated SDK found by `find_package`. Each installed header compiles independently. Separate applications link only UI or, when enabled, only Controls. Checks include version selection and the embedded manifest. |
| `subproject-consumer` | The UI application with `add_subdirectory` and the host build's DLL runtime library, with controls, examples and Composia's own tests disabled. |

## Test hooks

Some failures cannot be caused from outside: a device replacement failing halfway, or no
hardware device at all. `src/TestHooks.hpp` defines failure points that only the
`composia-testing` library compiles in, and only the `application-*` and `appearance-*` tests
link it; the library that is installed never carries them. The same library lets the
`appearance-*` tests stand in a chosen appearance for the system's, since changing the real
settings would change the desktop. The `UISettings` events that also report changes are not
triggered by any test. Device loss itself is injected as an
`HRESULT` from a drawing callback or by signaling the removal event: the tests do not reset
a GPU or qualify driver recovery.

## Coverage

```powershell
.\scripts\build.ps1 -Preset coverage -Test
```

This command instruments the library and tests with clang source-based coverage and
runs the full suite. It writes `coverage-html/index.html`, `coverage.txt` and
`coverage-functions.txt` under `out/build/coverage`. Reports cover `src` and `include`,
plus `controls/src` and `controls/include` when controls are enabled. This also works
when Composia itself lives under `external` or `out`.

The script fails if no library lines are reported or if any enabled library `.cpp`
file is missing from the report. A test executable must link a source file for LLVM
to report it, even at zero coverage. A run limited by `-TestLabel` measures only
that subset of tests.

## Continuous integration

Each push to main and each pull request builds x64 Debug and Release on Windows
Server 2022 and 2025. All four jobs run the core suite, including the installed
and source-tree consumers, and retain JUnit results. The 2025 Release job also
builds the benchmarks and runs both consumer applications against the released
vcpkg overlay in Debug and Release. It runs the WARP `smoke` subset and saves interaction timings
and callback counts. A separate Windows 2025 job runs the core suite under ASan.
[Workflow](../.github/workflows/windows.yml)

For client runtime qualification, dispatch the workflow from main with
`desktop` selected. Register dedicated interactive x64 Windows 10 and Windows
11 runners with labels `windows-10` and `windows-11` respectively. Each job
checks the actual client OS build and records desktop test results, including
CTest's explicit hardware-dependent skips. These jobs require a logged-in test
session on each client. Hosted server builds provide compiler and packaging
coverage. [Hosted runner inventory](https://github.com/actions/runner-images)

## Verified, and not verified

The suite passes on Windows 11 build 26300 with clang-cl 21.1.1, Windows SDK 10.0.26100.0,
and one 96-DPI monitor, on hardware and on WARP. The checks do not establish:

- Windows 10 behavior, including `SwapChainSurface`, which exists for Windows 10 but ran only
  on Windows 11, and hosted controls without a common-controls version 6 manifest.
- Moving between monitors with different scales. DPI changes are checked by sending the
  messages Windows sends; the classic check box glyph that colored check boxes use was not
  inspected at high DPI.
- Real pointer and keyboard input. The checks send messages; focus restoration is driven by
  `SetActiveWindow` and minimize and restore rather than Alt+Tab.
- IME composition in hosted EDIT controls, manual screen-reader navigation and announcements
  from readers other than NVDA.
- The system screen-capture picker, which needs a person; the capture checks pick their
  target through the SDK's desktop interop.
- Whether the update clip is ever needed: on this machine, drawing outside a partial
  update's rectangle did not reach the surface even without it.
- Real appearance changes. The change path is driven with a stand-in appearance and the
  messages Windows sends; switching the real dark mode, contrast theme, accent, or text size,
  and the `UISettings` events that report some of them, are not exercised.
- Consumers built with MSVC (`cl.exe`) rather than clang-cl.
