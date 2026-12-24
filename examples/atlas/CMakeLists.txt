composia_example(composia-atlas main.cpp Composia::Controls shell32 shlwapi wininet windowscodecs xmllite)
target_sources(composia-atlas PRIVATE Atlas.cpp Http.cpp Map.cpp World.cpp Tiles.cpp Trip.cpp Earth.rc)
