# Testing Composia

## Running the tests

Use `core` on a working desktop. The script runs tests on the caller's desktop.
The `desktop` and full suites open windows, so run them in an isolated session
where they cannot interrupt someone else's work.

```powershell
.\scripts\build.ps1 -Preset release -Test -TestLabel core   # no desktop
.\scripts\build.ps1 -Preset release -Test -TestLabel desktop
.\scripts\build.ps1 -Preset release -Test                   # both
.\scripts\build.ps1 -Preset asan -Test -TestLabel core
```

For automated desktop tests, create a private desktop with `CreateDesktop` and
start CTest with `STARTUPINFO.lpDesktop` set to its name. Leave the input desktop
unchanged. Desktop tests run serially. Capture cases can skip on an inactive
desktop. Use a dedicated interactive session for checks that need an active display.
CTest records exit code 77 as a skip for desktop scenarios. Check
`out/build/<preset>/Testing/Temporary/LastTest.log` and the script's
`out/build/<preset>/test-results-*.xml` for results.

The ASan preset uses clang-cl and the static CRT. It places the runtime DLL beside
the tests and omits examples, installation and package consumers. Stack-use-after-return
instrumentation is disabled for Windows exception handling. With Controls enabled,
`stress-lifetime` exercises destruction during dispatch with a fixed seed, 100,000
elements, a million signal emissions and 10,000 list replacements.

## Screen-reader and inspection tests

The optional `accessibility-tools` test runs a retained preferences panel, portable
NVDA and the Windows SDK's AccCheckConsole on an inactive desktop. It checks Tab
order, generated English speech, list selection and position, text navigation and
the completion notification after Apply. AccCheckConsole checks names, roles
and tree depth. With Controls enabled, `accessibility-playback` also checks a
dropdown, its selected option, a toggle and a slider.

NVDA uses a temporary profile and silent synthesizer. Verify audible speech and
foreground focus manually. The built-in UI Automation tests run independently.

With Python 3, a portable copy of NVDA and the Windows SDK Accessibility Checker installed,
configure their paths in the test build and run the external check.

```powershell
cmake --preset release `
  '-DCOMPOSIA_TEST_NVDA=C:/tools/nvda/nvda_noUIAccess.exe' `
  '-DCOMPOSIA_TEST_ACCCHECK=C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64/AccChecker/AccCheckConsole.exe'
cmake --build out/build/release
ctest --preset release -R '^accessibility-(tools|playback)$' --no-tests=error --output-on-failure
```

## What the tests check

List the scenarios registered by your build with `ctest --preset release -N`.
Use `-R` with a name or prefix to narrow the run. A suffix of `-warp` selects
the software device. For example, in an x64 developer shell, run both variants
of the retained window pixel test on a desktop.

```powershell
ctest --preset release -R '^element-window-pixels(-warp)?$' --no-tests=error
```

To debug a single scenario, run its executable directly, for example
`.\out\build\release\tests\composia-foundation-tests.exe native --warp`.

| Change | Where to start |
| --- | --- |
| Dependencies and packaging | `layers` checks [include direction](architecture.md#choosing-a-dependency). `package-consumer` checks a relocated install and version selection. `subproject-consumer` builds UI alone with the host's DLL runtime. |
| Lifetime and input | `core-signal`, `window-retire`, `element-routing`, `element-window-unhandled-keys` and `popup-window-*` cover reentry, capture, focus, keyboard routing and dismissal. |
| Layout and painting | `element-*`, `foundation-*` and `surface-pixels` check layout, clips, partial updates and composed pixels. [Resize and pane tests](resizing.md#regression-coverage) cover synchronized resizing, opt-out and shared child windows. |
| Labels, images and backgrounds | `core-retained-text`, `display-panel`, `display-image` and `display-placeholder` check text measurement and retained drawing. |
| Frames and display changes | `window-frame`, `window-extended`, `window-transparent`, `window-backdrop`, `dpi-*` and `appearance-*` exercise window styles, scaling and system settings. |
| Editing and accessibility | `text-box-*` covers plain and rich text, RTF, IME, clipboard and text ranges. `element-accessibility-*` and `controls-selection-providers` inspect the UI Automation tree. |
| Controls and large lists | `controls-*` covers progress, selection, tree positions, variable heights, row overlays and bounded realization across a million rows. Start with `controls-auto-suggest`, `controls-menu-below` and `controls-menu-measure` for popups. |
| Graphics | `application-*`, `virtual-*`, `foundation-swapchain*`, `texture-surface` and `capture-*` cover recovery, tile reuse, presentation and capture. |
| Examples | `clock-*` and `lens-*` exercise the applications. |

See [test registration](../tests/CMakeLists.txt) for build conditions, labels and
timeouts. Each public header is included twice in an otherwise empty source file
to catch missing dependencies and include guards.

## Test hooks

Only the `composia-testing` build includes [failure and appearance hooks](../src/TestHooks.hpp)
for the application and appearance tests. Tests simulate device loss by returning
an error from drawing or signaling the removal event. They leave the GPU and
system appearance settings alone.

## Coverage

```powershell
.\scripts\build.ps1 -Preset coverage -Test
```

Clang instruments the full suite. See `coverage-html/index.html`, `coverage.txt`
and `coverage-functions.txt` in `out/build/coverage` for UI and any enabled controls.
`-TestLabel` limits the results to that subset. The script rejects empty reports
and missing library `.cpp` files. Check that a test executable links each source
file so LLVM can report it even at zero coverage.

## Continuous integration

The [Windows workflow](../.github/workflows/windows.yml) runs Debug and Release
core tests on Windows Server 2022 and 2025, plus ASan on 2025. The 2025 Release
job also checks the published overlay in both configurations, the WARP smoke
subset and [list interaction](../benchmarks/README.md#headless-list-interaction).
It retains results and timings.

For client qualification, dispatch the workflow from main with `desktop` selected.
Use logged-in x64 runners labeled `windows-10` and `windows-11`. Each job checks
the OS build and records desktop results and skips.

## Verified, and not verified

Record the revision, OS build, toolchain, adapter and display scales. Report
passes, failures, skips and untested cases separately. Include the reason for
each skip. Check these desktop behaviors separately when relevant.

- Move a window between monitors at different scales. Inspect text and native controls.
- Use a physical keyboard and pointer, Alt+Tab, a native EDIT with an IME and a screen reader.
- Switch contrast, color and text size in Windows to exercise real settings notifications.
- Use the capture picker on an active display. Record any unsupported graphics features.
- Qualify driver recovery and other consumer toolchains on the systems you intend to support.
