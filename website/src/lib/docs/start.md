# Introduction

Composia is a C++23 static library for building native Windows desktop applications on Windows Composition.

## How a frame reaches the screen

A mouse click, a resize or new data changes part of your application. You update your model and mark the affected area dirty. Composia collects those requests and calls your painter. Windows Composition keeps the resulting pixels and runs animations on the visual tree, even while the UI thread waits for input.

You can reach the underlying HWND, COM interfaces and C++/WinRT objects directly. Your application chooses how it stores data, schedules work and draws its interface.

## Choose a starting point

| I want to… | Start with |
| --- | --- |
| Draw a custom window with Direct2D | [Your first window](/docs/quickstart/) |
| Put a search field beside the Windows caption buttons | [Extended title bars](/docs/windows/#extending-content-into-the-title-bar) |
| Add shortcuts that leave typing keys to the editor | [Unhandled keys](/docs/windows/#shortcuts-on-unhandled-keys) |
| Lay out interactive content on one surface | [Retained elements](/docs/elements/) |
| Display text, a bitmap or a custom background | [Labels, images and panels](/docs/elements/#labels-images-and-panels) |
| Edit Unicode text with native selection and IME | [Text input](/docs/text-input/) · [Rich text and RTF](/docs/text-input/#rich-text-and-rtf) |
| Reuse control behavior and draw my own interface | [Lookless controls](/docs/controls/) |
| Show search results as someone types | [AutoSuggest](/docs/controls/#suggestions-for-a-text-field) |
| Browse a large collection or tree | [Lists and trees](/docs/lists/) |
| Resize several panes together | [Resizable panes](/docs/resizing/) |
| Present Direct3D 11 content | [GPU content](/docs/gpu/) |
| Capture a window and inspect pixels | [Screen capture](/docs/capture/) · [Lens](/docs/examples/#composia-lens) |
| Compare redraw latency, throughput and memory | [Benchmarks](/docs/benchmarks/) |
| Find a specific type or callback | [API reference](/docs/api/) |

## Two libraries

`Composia::UI` provides windows, drawing surfaces, input, retained elements, text editing and accessibility. It also includes a window-based `Button` with a default painter. Its only external dependencies are the WIL and C++/WinRT headers.

`Composia::Controls` adds commands, observable state, controls and virtual lists. Linking this optional target also links UI. Supply renderers for the controls you use.

## Which version is this?

These pages and the interactive guide describe **{{dev}}** from the development checkout. The release overlay installs **{{release}}**. Build from source for extended title bars, retained labels and images, rich text and the latest controls. When upgrading, [check resize callbacks](/docs/resizing/#check-resize-handlers-when-upgrading) and review the [migration guide](/docs/releases/#moving-a-03-application-to-04).

[Install Composia](/docs/installation/) to run the examples on Windows, or explore the [interactive guide](/guide/) in your browser.

# Installation

Build the development checkout to try the current API, or use the vcpkg overlay for the published release.

## Requirements

{{requirements}}

Use an x64 Windows desktop environment. The build script finds the Visual Studio C++ tools and prefers the bundled clang-cl when available. For the manual CMake commands below, open an x64 Visual Studio developer PowerShell session.

## Build from source

{{build}}

The script initializes the pinned vcpkg checkout, installs WIL and C++/WinRT and builds the Release preset with Ninja. This command runs the core tests without opening windows. See [testing](/docs/testing/) for the full suite and desktop isolation.

Run the first example from the Composia root.

```powershell
.\out\build\release\examples\clock\composia-clock.exe
```

Press **2** for Timer and **S** to start it. Press **F** for Mini view to keep the timer above other windows. Press **F** again for Full view.

Continue to [Your first window](/docs/quickstart/) to use the checkout in your own project.

## Install the development SDK

The examples run from the build tree. Install the SDK only to use Composia from another project. After a successful build, run this command from the repository root in the shell that ran the build script.

```powershell
cmake --install out/build/release --prefix C:/libs/composia
```

Set `CMAKE_PREFIX_PATH` to that directory in the consuming project. Keep WIL and C++/WinRT available to CMake through vcpkg. The SDK uses the static CRT, so set the runtime library before defining any executable.

{{cmake}}

The development package matches the **0.4** line. An exact request for 0.4.0 will fail while the package carries the development suffix.

## Use the release overlay

The checked-in overlay pins **{{release}}**. In an existing application, clone the repository into `vendor/Composia` and pin the checkout to the revision you plan to use. Add `"composia"` to the dependencies in your vcpkg manifest. To include the optional controls, follow the repository’s consumer test.

{{port}}

Set `VCPKG_ROOT` to your vcpkg installation. Use the same CMake settings as above with `find_package(Composia 0.3 CONFIG REQUIRED)` for this release. Configure and build from the application directory.

{{overlay}}

To consume the same tagged source directly, use the following declaration instead of `find_package(Composia …)`. Supply WIL and C++/WinRT separately through the parent project’s toolchain.

{{fetch}}

See [configuration](/docs/configuration/) for build switches and [releases](/docs/releases/) for SDK ZIP installation and migration notes.

# Your first window

Create a standalone desktop application that draws a colored rectangle and repaints it as the window changes size.

## 1. Set up the project

Follow [Build from source](/docs/installation/#build-from-source) first. Create a sibling folder called `FirstWindow` next to the Composia checkout. You will add two files to this new folder. The commands below reuse the checkout’s bootstrapped vcpkg and installed dependencies.

Save this as `CMakeLists.txt`. Building Composia as a subdirectory uses your project’s runtime and skips its own examples and tests by default.

```cmake
cmake_minimum_required(VERSION 3.25)
project(FirstWindow LANGUAGES CXX)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_subdirectory(../Composia composia-build)

add_executable(first_window WIN32 main.cpp ${COMPOSIA_MANIFEST})
target_link_libraries(first_window PRIVATE Composia::UI)
```

## 2. Draw into a surface

Save this complete example from the repository README as `main.cpp`.

{{hello}}

The constructor creates the HWND with composition content and immediately attaches a shared target. The painter receives the size in device-independent pixels (DIPs). It clears the canvas and draws an inset bar whose width follows the client area.

## 3. Build and run

From `FirstWindow`, use an x64 Visual Studio developer PowerShell session with clang-cl on your path. The toolchain reads the checkout’s dependency manifest and reuses its package directory.

```powershell
$repo = (Resolve-Path ../Composia).Path
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_CXX_COMPILER=clang-cl `
  "-DCMAKE_TOOLCHAIN_FILE=$repo/external/vcpkg/scripts/buildsystems/vcpkg.cmake" `
  "-DVCPKG_INSTALLED_DIR=$repo/out/vcpkg_installed" `
  "-DVCPKG_MANIFEST_DIR=$repo" -DVCPKG_MANIFEST_MODE=ON `
  -DVCPKG_TARGET_TRIPLET=x64-windows-static -DVCPKG_HOST_TRIPLET=x64-windows-static
cmake --build build
.\build\first_window.exe
```

## 4. Change the result

Change the brush color from `0x6FE6C8` to `0xFFB454`, build again and launch the executable. Resize the window. The left and right insets stay at 24 DIPs. Composia prepares each new size automatically for this resizable composition window. Use the size passed to the painter because the HWND can still report the previous size. See [resize timing](/docs/resizing/#keep-the-content-with-the-edge-of-the-window).

## What to keep in a real application

- Keep `Application` alive through every window and release window objects before calling `close()`. The inner scope in the example enforces this order.
- Store device-independent state between paints. A brush returned by `solid_brush` belongs to the current drawing scope.
- Handle exceptions at the entry point. The [Clock example](/docs/examples/#composia-clock) also follows Windows appearance settings and adds an accessible button.

To try a program from the [interactive guide](/guide/), replace `main.cpp` with its download. For a lesson marked `Composia::Controls`, change the link line to `target_link_libraries(first_window PRIVATE Composia::Controls)`. This target also links UI.

# Configuration

Choose a build preset, select the library components you need and embed the Windows manifest.

## Presets

Run `.\scripts\build.ps1 -Preset release` from the checkout. Replace `release` with another preset to change the build. Each preset has its own output under `out/build/<preset>`.

| Preset | Configuration | Use |
| --- | --- | --- |
| `debug` | Debug | Step through an example or test. This is the script default. |
| `release` | Release | Build optimized examples and an installable SDK. |
| `asan` | RelWithDebInfo | Check standalone tests with AddressSanitizer. The preset disables examples and installation. |
| `coverage` | Debug | Collect clang source coverage with the script’s `-Test` switch. |

## CMake options

{{options}}

The standalone ASan preset requires the static multithreaded CRT, tests enabled and installation, examples, benchmarks and coverage disabled. Use the preset to configure them together.

## Select a component

For a development SDK installation, require the target you consume. A missing component then fails configuration immediately.

```cmake
find_package(Composia 0.4 CONFIG REQUIRED COMPONENTS Controls)
target_link_libraries(my_app PRIVATE Composia::Controls)
```

To build only the foundation, set `COMPOSIA_BUILD_CONTROLS=OFF` when building Composia, request the `UI` component in your application and link `Composia::UI`.

## Embed the manifest

Add `${COMPOSIA_MANIFEST}` to your executable’s sources. It opts into PerMonitorV2 DPI awareness and version 6 common controls. If you maintain your own manifest, include the equivalent declarations from [composia.manifest]({{repo}}/resources/composia.manifest).

Layout coordinates use DIPs, with 96 DIPs to an inch. Window surfaces use physical pixels. When the monitor scale changes, recalculate child window placement from `on_resize`. See [windows and input](/docs/windows/).

## Resolve build issues

| Symptom | Check |
| --- | --- |
| CMake rejects the platform or compiler | Use an x64 Visual Studio developer shell with clang-cl. Configure a fresh build directory if CMake already cached a different compiler. |
| The package cannot find WIL or C++/WinRT | Check the vcpkg toolchain, installed directory and target triplet. |
| `cmake --install` reports `Not a file` for `cmake_install.cmake` | Return to the repository root. `out/build/release` is relative to the current directory, so the command fails from inside the build tree. |
| A version request fails | Match the installed minor line and omit `EXACT` for development builds. |
| Linker reports a runtime mismatch | Set the static CRT option before adding consumer targets and build the matching configuration. |
| Capture tests skip | Run the desktop suite in an active interactive session. See [testing](/docs/testing/). |

# Examples

Two native applications show how to combine the public APIs in a working program.

Build the [Release preset](/docs/installation/) with examples enabled. Clock uses
UI alone. Lens also needs the optional controls target. Run the commands
below from the repository root.

## Composia Clock

{{clock}}

## Composia Lens

{{lens}}
