composia_example(composia-lens main.cpp Composia::Controls d3d11 d3dcompiler shell32 windowscodecs)
target_sources(composia-lens PRIVATE
    Color.cpp
    LensModel.cpp
    LensRenderer.cpp
    LensWindow.cpp
    Palette.cpp
    Panels.cpp
    Theme.cpp
    Viewport.cpp
)
