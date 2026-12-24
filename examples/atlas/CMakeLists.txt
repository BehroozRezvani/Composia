composia_example(composia-atlas main.cpp Composia::Controls cabinet normaliz shell32 shlwapi wininet windowscodecs winsqlite3 xmllite)
target_sources(composia-atlas PRIVATE
    Atlas.cpp
    Cartography.cpp
    Drawn.cpp
    Http.cpp
    Map.cpp
    Offline.cpp
    Shapes.cpp
    Tiles.cpp
    Trip.cpp
    World.cpp
    Earth.rc
)
