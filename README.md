# Composia

Composia is a small C++23 library for native Windows applications. Draw with Direct2D,
DirectWrite or Direct3D 11. Windows Composition keeps the pixels and runs animations
while the UI thread waits for input.

- `Composia::UI` provides windows, retained layout, drawing, native controls, text
  editing, accessibility and graphics device recovery. Native handles remain available.
- `Composia::Controls` adds optional [lookless controls](docs/guide.md#lookless-controls).
  Composia handles interaction and your application draws the controls.

Both targets are static libraries. The only external dependencies are the WIL and
C++/WinRT headers.

## Requirements

- Windows 10 version 1903 or later on x64. `TextureSurface` requires Windows 11 with composition texture support.
- Visual Studio C++ build tools and Windows SDK 10.0.26100.0 or later
- clang-cl with C++23 support, CMake 3.25 or later, Ninja and Git

## Examples

[Build the Release preset](#building) and run the programs from the repository root,
for example `.\out\build\release\examples\clock\composia-clock.exe`. They run from the
build tree, so there is nothing to install.

| Application | What to try | Library |
| --- | --- | --- |
| [Clock](examples/clock/README.md) | Float a timer above other windows, record laps or set an alarm | UI |
| [Editor](examples/editor/README.md) | Edit documents in tabs like Windows 11's Notepad, in one window or several | UI and Controls |
| [Lens](examples/lens/README.md) | Magnify a window or what is under the pointer, measure and collect colors | UI and Controls |
| [Atlas](examples/atlas/README.md) | Browse OpenStreetMap offline, search it and find the way on foot or by bicycle | UI and Controls |

The [drawing comparison](benchmarks/README.md) measures startup, memory,
executable size and render timings for Composia, Direct2D and GDI.

## A first window

```cpp
#include <composia/Application.hpp>
#include <composia/CompositionWindowTarget.hpp>
#include <composia/ScopedSurfaceDraw.hpp>

// A window whose client area is drawn with Direct2D into a Composition surface.
class HelloWindow final : public composia::Window {
public:
    explicit HelloWindow(composia::Application& app)
        : Window(app, L"Hello, Composia", 480, 240, Content::composition),
          target_(*this, composia::CompositionWindowTarget::Hosting::shared) {}

private:
    void on_resize() override { application().update(*this, [] {}); }
    void on_paint() override {
        target_.render(*this, [](composia::ScopedSurfaceDraw& draw, composia::numerics::float2 size) {
            draw.context()->Clear(D2D1::ColorF(0x101923));
            draw.context()->FillRectangle({24, 24, size.x - 24, 72}, draw.solid_brush(0x6FE6C8));
        });
    }

    composia::CompositionWindowTarget target_;
};

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int showCommand) {
    composia::Application app;
    {
        HelloWindow window{app};
        window.show(showCommand);
        app.run();
    }
    app.close();
    return 0;
}
```

## Building

```powershell
git clone --recurse-submodules https://github.com/BehroozRezvani/Composia.git
cd Composia
.\scripts\build.ps1 -Preset release -Test -TestLabel core
```

The script sets up Visual Studio and the pinned vcpkg dependencies. This command
builds Release and runs the core tests without opening windows. See
[testing](docs/testing.md) for desktop tests and other presets, and
[contributing](CONTRIBUTING.md) for the development workflow.

## Using Composia

### With vcpkg

In an x64 Visual Studio developer shell, clone Composia into your application's
`vendor/Composia` directory. Pin the checkout to your chosen release. Add
`"composia"` to the dependencies in the application's vcpkg manifest, or request
`{ "name": "composia", "features": ["controls"] }` for the lookless controls.
Use the overlay from that checkout with your usual vcpkg toolchain:

```powershell
cmake -S . -B build -G "Ninja Multi-Config" -DCMAKE_CXX_COMPILER=clang-cl `
  "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
  "-DVCPKG_OVERLAY_PORTS=$PWD/vendor/Composia/ports" -DVCPKG_TARGET_TRIPLET=x64-windows-static
cmake --build build --config Release
```

The overlay installs Debug and Release libraries. In the CMake example below,
keep the static runtime setting and use `find_package(Composia 0.3 CONFIG REQUIRED)`.
[Consumer project](tests/consumer/CMakeLists.txt) · [Example manifest](tests/port/vcpkg.json)

### With CMake

To use the development checkout from another project, install it after building Release.
Run this from the repository root, in the shell that ran the build script.

```powershell
cmake --install out/build/release --prefix C:/libs/composia
```

`out/build/release` is relative to the current directory. From inside the build tree,
such as an example's folder, CMake reports `Not a file` for `cmake_install.cmake`.

```cmake
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
find_package(Composia 0.4 CONFIG REQUIRED)
add_executable(my_app WIN32 main.cpp ${COMPOSIA_MANIFEST})
target_link_libraries(my_app PRIVATE Composia::UI)
```

Set `CMAKE_PREFIX_PATH` to the install directory. Match the SDK's static CRT
before defining application targets. Supply WIL and C++/WinRT through your toolchain.

For a source build, `add_subdirectory` and FetchContent inherit the parent project's
runtime. This example pins the published release. See [version selection](docs/releases.md)
for the difference between the release and development APIs.

```cmake
include(FetchContent)
FetchContent_Declare(composia
    GIT_REPOSITORY https://github.com/BehroozRezvani/Composia.git
    GIT_TAG v0.3.0
    GIT_SUBMODULES "")  # Composia's vcpkg submodule is not needed here
FetchContent_MakeAvailable(composia)
```

Embed `COMPOSIA_MANIFEST` or declare PerMonitorV2 DPI awareness and common controls
version 6 in your own application manifest.

## Headers

Include the header for the type you use. Browse [UI headers](include/composia),
[optional controls](controls/include/composia) or the [API reference](https://behroozrezvani.github.io/Composia/docs/api/).
The [dependency guide](docs/architecture.md#choosing-a-dependency) maps headers to targets.

## Documentation

- [Guide](docs/guide.md) and [resizable panes](docs/resizing.md)
- [Architecture and ownership](docs/architecture.md)
- [Engineering principles and development guidelines](docs/engineering-principles.md)
- [Contributing](CONTRIBUTING.md), [testing](docs/testing.md) and [developer website](website/README.md)
- [Releases and compatibility](docs/releases.md) and [changelog](CHANGELOG.md)

## License

[MIT](LICENSE)
