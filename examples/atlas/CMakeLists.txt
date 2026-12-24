composia_example(composia-atlas main.cpp Composia::Controls cabinet normaliz shell32 shlwapi wininet windowscodecs winsqlite3 xmllite)
target_sources(composia-atlas PRIVATE
    Atlas.cpp
    Cartography.cpp
    Drawn.cpp
    Gazetteer.cpp
    Http.cpp
    Map.cpp
    Names.cpp
    Offline.cpp
    Shapes.cpp
    Tiles.cpp
    Trip.cpp
    World.cpp
    Earth.rc
)

# Packs the names that Atlas brings along. Only for whoever updates them.
add_executable(composia-atlas-pack EXCLUDE_FROM_ALL pack.cpp Names.cpp World.cpp)
target_link_libraries(composia-atlas-pack PRIVATE Composia::UI cabinet normaliz)
