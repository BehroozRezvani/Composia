# Releases and compatibility

Use the latest patch of the minor line your application has tested. An annotated
`vMAJOR.MINOR.PATCH` tag identifies the source, submodule pin, public headers,
and build recipes. Published version tags and release assets are immutable.
Corrections get a new patch version.

The initial 0.3.0 release was reissued once to correct the editor menu bar.
The changelog identifies the original build and the updated vcpkg port revision.

| Change | Compatibility commitment |
| --- | --- |
| 0.x patch | Existing source using documented headers, CMake targets and components continues to build. Bug fixes may change behavior that contradicted the guide. |
| 0.x minor | May add or change public APIs. Source-breaking changes and upgrade steps go in the changelog. |
| 1.0 and later | Breaking documented API changes require a new major version. Backward-compatible features can ship in a minor release. |

The CMake package uses `SameMinorVersion`. Use
`find_package(Composia 0.3 CONFIG REQUIRED)` for the line, or
`find_package(Composia 0.3.0 EXACT CONFIG REQUIRED)` to pin a patch.

This development checkout builds **0.4.0-dev**. Use
`find_package(Composia 0.4 CONFIG REQUIRED)` for that line. A development
install cannot satisfy an exact request for 0.3.0 or 0.4.0. CMake's
`Composia_VERSION` and the header's `COMPOSIA_VERSION_STRING` include the
suffix. The numeric `COMPOSIA_VERSION` omits it. Pin a commit to reproduce
a development build. The vcpkg overlay still installs the published 0.3.0
library and its consumer test requests that exact version.

Public headers and exported targets are covered. Private headers, examples and
test helpers can evolve between releases. Rebuild consumers when upgrading
the static library. Binary compatibility across toolsets, runtime choices or
configurations is outside the compatibility commitment.

## Moving a 0.3 application to 0.4

Link `Composia::UI` for the foundation alone. An application using controls
can link `Composia::Controls` alone, which brings in UI. The umbrella
`<composia/Controls.hpp>` still works. For smaller dependencies, include
`Command.hpp`, `Control.hpp`, `List.hpp` or `Picker.hpp` from `composia/`.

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

The installed package test builds each public header independently and
runs separate UI and controls applications. The overlay test runs the
same applications against the tagged SDK in Debug and Release.

## Installing release assets

The x64 SDK ZIP contains Debug and Release static libraries, headers, the
application manifest and CMake package files. Extract it and set
`CMAKE_PREFIX_PATH` to its root. Supply WIL and C++/WinRT through your vcpkg
toolchain, then use the same `find_package` and static CRT settings as the
source install. The editor ZIP contains a runnable application and its license.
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
   qualification in the release notes. Inspect the editor and verify its
   document round trip. Review the Windows CI results for the release commit.
3. Build both configurations, then run `./scripts/package-release.ps1`. Check
   both ZIP files and test a consumer against the extracted SDK. The archives
   and their SHA-256 manifest are written to `out/dist`.
4. Create the annotated version tag on the verified commit. Push the tag and
   publish a GitHub Release containing both ZIPs, checksums, migration notes and
   links to the reference application and measured comparison.
5. Advance the project and root manifest to the next development version and
   restore the `-dev` suffix in the manifest and SDK. Leave the overlay pinned
   to the release.
