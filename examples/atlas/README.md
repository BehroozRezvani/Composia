# Composia Atlas

Explore [OpenStreetMap](https://www.openstreetmap.org/), bookmark places and
plan a trip. From the repository root, run
`.\out\build\release\examples\atlas\composia-atlas.exe`. Atlas uses
`Composia::Controls` and needs no API key. Start with `--offline` to use only
the embedded Natural Earth map.

![Atlas showing a walk through the streets of Soho, London](atlas.png)

- Drag the map to pan, or roll the wheel to zoom at the pointer, down to
  street names, shops and house numbers. With the map focused, use arrows to pan, Shift for a larger step, + and − to zoom, and
  Home or **World** for the world view. The scale is local to the map center.
- The button at the lower left chooses the map. **Streets** shows
  OpenStreetMap's own pictures. **Drawn** is drawn by Atlas, in the language
  and the light or dark theme of Windows. **Simple** is built in and asks
  nothing of any server.
- Press Ctrl+F or click **Search Atlas**. Type a city or country name, or
  paste decimal coordinates such as `51.5074, -0.1278`. Enter selects the
  first match. Use the arrows to browse. **Cities** and **Countries** open
  the local indexes. Escape or a click on the map closes the results.
- **Bookmark** adds a result to **Saved**. Press it again to remove it.
  **Recent** lists the last twelve places you chose from the local index. The
  target button above the zoom controls returns to the selected place, or to
  the world view when nothing is selected.
- Click the map to add a stop, or use **Add stop** or Enter on the map to
  mark the center. A stop on a city takes its name. Drag a stop to move it.
  Undo or Backspace removes the last one.
- **Trip** lists the stops with the distance from the one before. Move a
  stop with the arrow buttons or Ctrl+Up and Ctrl+Down, and remove it with
  Delete. **Save** writes a GPX route that navigation devices and other maps
  read. **Open** or a file on the command line brings one back. Distances follow great circles, in the
  units of your region. The lines sketch the trip and do not follow roads.
- Right-click the map to add or remove a stop, center the map or copy the
  coordinates of that point.
- Bookmarks, the trip and the view are kept in
  `%LOCALAPPDATA%\Composia\Atlas` for the next start.
- **Web search ↗** sends the search text to OpenStreetMap in your browser.
  The directions arrow in the search bar opens the last stop, selected
  place or map center. With two or more stops it requests directions
  between the last two. These actions share the query or coordinates
  only when activated, including in offline mode.

## Street tiles

[© OpenStreetMap contributors](https://www.openstreetmap.org/copyright).
By default, Atlas requests tiles for the visible area from the
OSM Foundation's [standard tile service](https://operations.osmfoundation.org/policies/tiles/).
The service receives your IP address and which tiles you view. Windows
manages the HTTP cache. Searches as you type and distance calculations
run locally.

The map uses Web Mercator to about 85° north and south. A `VirtualSurface`
retains the viewport and a margin drawn locally. Natural Earth fills in while
street tiles load or when they are unavailable. Atlas supports tile zoom
levels 0 through 19, and stops only at whole levels, where the names on the
tiles are as sharp as they were drawn. Composition limits a surface to 2^24
pixels, so from level 13 the surface is a window that moves over the world.
Two workers fetch and decode PNGs off the UI thread. The last 128 tiles that
left the view stay decoded, and an enlarged piece of one stands in until a
closer tile arrives. Dragging a stop repaints only the tiles that it and its two lines cross.

To change providers, set `COMPOSIA_ATLAS_TILE_URL` to an HTTPS template
with `{z}`, `{x}` and `{y}` for 256 × 256 PNG tiles. For a local server,
`http://127.0.0.1:8080/{z}/{x}/{y}.png` also works. Check the provider's
terms and update the attribution if needed.

## The drawn map

OpenFreeMap © OpenMapTiles. Data from
[OpenStreetMap](https://www.openstreetmap.org/copyright).
For the **Drawn** map, Atlas requests tiles from
[OpenFreeMap](https://openfreemap.org/), which receives your IP address and
which tiles you view.

A tile holds shapes and names instead of a picture, as
[Mapbox vector tiles](https://github.com/mapbox/vector-tile-spec) in the
[OpenMapTiles schema](https://openmaptiles.org/schema/).
`Shapes.cpp` reads one and `Cartography.cpp` draws it with Direct2D into the
same 256-pixel tiles that the pictures come in, on the same two workers. The
shapes end at level 14. Closer levels draw a smaller piece larger, so the map
stays sharp down to house numbers. A name that crosses the edge of a tile is
placed alike by both neighbors.

To use another server, set `COMPOSIA_ATLAS_SHAPE_URL` to the HTTPS address of
its TileJSON, or to a template with `{z}`, `{x}` and `{y}`. A local server
works as above.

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
