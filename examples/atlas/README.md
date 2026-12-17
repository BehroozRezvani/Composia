# Composia Atlas

Explore an offline world map, find a city and measure a journey. Run
`examples\atlas\composia-atlas.exe` from the build directory. Atlas needs
`Composia::Controls` at build time. It needs no key or network connection.

![Atlas with the world fitted to the window](atlas.png)

- Drag to pan and turn the wheel to zoom at the pointer. With the map focused,
  use the arrow keys, Shift for a larger step, + and − to zoom and Home to fit
  the world. The small map in the sidebar tracks the viewport.
- Press Ctrl+F and type part of a name. Enter moves to the first result. Move
  through the results with the arrows. Bookmark pins a place to the top of
  matching results for this session. Press it again on a saved place to unpin.
- Click to add a stop, or use Enter on the map to mark the center. Backspace
  removes the last stop. The distance sums the shorter great-circle arcs on
  a sphere. The straight segments on the map are a sketch of the trip.
  Atlas has no street or routing data.

The map uses a plate carrée projection. It shows the entire world, with
increasing distortion toward the poles. A `VirtualSurface` keeps only tiles
around the viewport. Panning reuses the overlapping tiles. The brush scales
between raster resolutions. Labels are placed once per resolution so adjacent
tiles agree on which names fit.

## Map data

The [Natural Earth](https://www.naturalearthdata.com/about/terms-of-use/)
1∶50 million data is in the public domain. The embedded resource contains
242 countries and territories, 412 lakes and 1,251 populated places. Names
and boundaries reflect this edition. Coordinates are rounded to 16 bits on
each axis. Distances and borders are approximate.

The checked-in `earth.bin` builds with the Windows resource compiler. To
reproduce it, run `node examples/atlas/pack.mjs` from the repository root
with Node 22 or later. This downloads three
[GeoJSON files from v5.1.2](https://github.com/nvkelso/natural-earth-vector/tree/v5.1.2/geojson)
and verifies their SHA-256 hashes. Pass a directory of those files as the
first argument to regenerate offline.
