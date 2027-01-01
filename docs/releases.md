# Releases and compatibility

An annotated `vMAJOR.MINOR.PATCH` tag pins the source, vcpkg revision and build
recipes. Published tags and release assets are immutable. Corrections ship as
new patches. See the [changelog](../CHANGELOG.md) for the 0.3.0 reissue.

| Change | Compatibility commitment |
| --- | --- |
| 0.x patch | Existing source using documented headers, CMake targets and components continues to build. Bug fixes may change behavior that contradicted the guide. |
| 0.x minor | May add or change public APIs. Source-breaking changes and upgrade steps go in the changelog. |
| 1.0 and later | Breaking documented API changes require a new major version. Backward-compatible features can ship in a minor release. |

The policy covers public headers and exported targets. Rebuild consumers when
upgrading the static library. Private headers, examples and test helpers can
change between releases. Binary compatibility across toolsets, runtimes or
configurations is outside this policy.

CMake uses `SameMinorVersion`. Match the version in `find_package` to your SDK.

| Source | Request |
| --- | --- |
| Published vcpkg overlay | `0.3` for the minor line or `0.3.0 EXACT` for the published patch |
| Development checkout | `0.4` and pin the source commit for reproducible builds |

Development builds report `0.4.0-dev` in `Composia_VERSION` and
`COMPOSIA_VERSION_STRING`. The numeric `COMPOSIA_VERSION` omits the suffix.
A development install cannot satisfy `0.4.0 EXACT`.

## Moving a 0.3 application to 0.4

Link `Composia::UI` for the foundation alone. An application using controls
can link `Composia::Controls` alone, which brings in UI. The umbrella
`<composia/Controls.hpp>` still works, though `List.hpp` (and therefore
`Controls.hpp`) no longer includes `<composia/ElementAccessibility.hpp>`:
code inspecting `ElementAccessibility` descriptors should include
`<composia/ElementAccessibility.hpp>` directly. For smaller dependencies, include
`Command.hpp`, `Control.hpp`, `List.hpp`, `Picker.hpp` or `Progress.hpp` from `composia/`.
The retained `Text`, `Image` and `Panel` elements and rich text editing
with `TextBox` need only UI.

Resizable top-level windows created with `Window::Content::composition` now
[prepare content before Windows applies a size](resizing.md#keep-the-content-with-the-edge-of-the-window).
This includes the default `ElementWindow`. Move layout from `WM_SIZE` to
`on_resize` and composition drawing from `WM_PAINT` to `on_paint`.
Replace calls to `GetClientRect` in these handlers with `client_pixels()` or `client_bounds()` and
read screen coordinates at `WM_WINDOWPOSCHANGED`. If a handler needs the
previous callback timing, call `set_synchronized_resize(false)` before showing
the window. On a shared top-level target, read `logical_size()` for the size in
DIPs. The root and canvas can now size themselves relative to the window during a drag.

In 0.4 a control inherits its palette until given its own. Pass an explicit
`StyleTokens` value where a 0.3 call used a bare braced initializer.
This code builds on both versions.

```cpp
const composia::controls::StyleTokens palette{.accent = 0x123456};
choices.set_tokens(palette);
choices.set_popup_tokens(palette);
auto effective = choices.tokens();
```

`tokens()` now returns the resolved palette by value. Take a fresh copy
after a theme change. In 0.4 pass `std::nullopt` to resume inheritance,
or `StyleTokens{}` for the default palette. A bare `{}` now selects
inheritance. Use `own_tokens()` to inspect an explicit override.

Store scroll offsets and limits as `double`. This applies to `Element` and
`ScrollView::ScrollPosition`. Match the types in calls such as
`std::clamp(offset, 0.0, limit)`. Whole-list overlays and `row_bounds()` still
use single-precision coordinates.

The second argument of `set_row_renderer` draws above the row's content.
Ordinary one-argument calls still compile and clear the overlay. If you use
a pointer to this member of `List`, `Picker`, `ContextMenu` or `AutoSuggest`,
pass both renderers, using `{}` for an empty overlay.

Resizable borderless windows now use the system outline by default.
Set `options.border = composia::Window::Border::none` to hide it.
Use `Window::Frame::extended` if you want to draw in the title bar and
keep the Windows caption buttons.

`ElementWindow` now disables the Windows input method (IME) unless the focused
element overrides protected `Element::accepts_ime()`. Editable non-password
`TextBox` controls opt in automatically. Custom 0.3 text editors built on
`Element::on_text_input` should override `accepts_ime()` to return `true` (and
call `update_ime()` when editability changes while focused) to keep IME enabled.
`List` leaves IME disabled so single-key shortcuts and type-ahead still receive
virtual keys under CJK input methods; as a trade-off, `List` type-ahead does not
use IME composition.

## Installing release assets

The x64 SDK ZIP contains Debug and Release static libraries, headers, the
application manifest and CMake package files. Extract it and set
`CMAKE_PREFIX_PATH` to its root. Supply WIL and C++/WinRT through your vcpkg
toolchain, then use the same `find_package` and static CRT settings as the
source install.
Verify downloads against `SHA256SUMS` on the release page.
[Installation](../README.md#using-composia) · [Releases](https://github.com/BehroozRezvani/Composia/releases)

## Cutting a release

1. Set the CMake project version and the root vcpkg manifest's `version-semver`
   to the release version. Drop `-dev` from `COMPOSIA_SDK_VERSION` in
   `CMakeLists.txt`. Update the changelog date and migration notes. Pin
   the overlay's source revision to the commit containing the intended public
   library. Check the package and consumer manifests against the vcpkg baseline.
2. Run Debug and Release core tests, the overlay consumer and the relevant
   hardware/WARP desktop tests. Record OS versions, skips and any outstanding
   qualification in the release notes. Review the Windows CI results
   for the release commit.
3. Build both configurations, then run `./scripts/package-release.ps1`. Test a
   consumer against the extracted SDK. The SDK ZIP and its SHA-256 manifest
   are written to `out/dist`.
4. Create the annotated version tag on the verified commit. Push the tag and
   publish a GitHub Release containing the SDK ZIP, checksum, migration notes
   and links to the examples and measured comparison.
5. Advance the project and root manifest to the next development version and
   restore the `-dev` suffix in the manifest and SDK. Leave the overlay pinned
   to the release.
