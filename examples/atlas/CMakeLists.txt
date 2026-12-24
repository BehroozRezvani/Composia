composia_example(composia-atlas main.cpp Composia::Controls bcrypt cabinet normaliz shell32 shlwapi wininet windowscodecs winsqlite3 xmllite)
target_sources(composia-atlas PRIVATE
    Atlas.cpp
    Cartography.cpp
    Drawn.cpp
    Files.cpp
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

# Ninja does not look into resource files.
set_source_files_properties(Earth.rc PROPERTIES OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/earth.bin;${CMAKE_CURRENT_SOURCE_DIR}/packs.txt;${CMAKE_CURRENT_SOURCE_DIR}/towns.bin")

# Packs the names that Atlas brings along. Only for whoever updates them.
add_executable(composia-atlas-pack EXCLUDE_FROM_ALL pack.cpp Files.cpp Names.cpp World.cpp)
target_link_libraries(composia-atlas-pack PRIVATE Composia::UI bcrypt cabinet normaliz)
