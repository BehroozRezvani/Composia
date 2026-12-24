composia_example(composia-atlas main.cpp Composia::Controls shell32 shlwapi wininet windowscodecs xmllite)
target_sources(composia-atlas PRIVATE
    Atlas.cpp
    Cartography.cpp
    Drawn.cpp
    Http.cpp
    Map.cpp
    Shapes.cpp
    Tiles.cpp
    Trip.cpp
    World.cpp
    Earth.rc
)
