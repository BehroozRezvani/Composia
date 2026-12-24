# Composia Atlas

Explore [OpenStreetMap](https://www.openstreetmap.org/), bookmark places,
plan a trip and take a town with you offline. From the repository root, run
`.\out\build\release\examples\atlas\composia-atlas.exe`. Atlas uses
`Composia::Controls` and needs no API key. Start with `--offline` to use only
the embedded Natural Earth map and the areas you downloaded.

![Atlas showing a walk from Cambridge station to Parker's Piece with its turns](atlas.png)

- Drag the map to pan, or roll the wheel to zoom at the pointer, down to
  street names, shops and house numbers. With the map focused, use arrows to pan, Shift for a larger step, + and − to zoom, and
  Home or **World** for the world view. The scale is local to the map center.
- The button at the lower left chooses the map. **Streets** shows
  OpenStreetMap's own pictures. **Drawn** is drawn by Atlas, in the language
  and the light or dark theme of Windows. **Simple** is built in and asks
  nothing of any server.
- **Offline** downloads the part of the map in view, for the times without a
  connection. Cambridge takes about 6 MB. Select an area to go there, and
  delete it with Delete or the button below the list. The same panel has the
  street names of the country on the map, a few MB each. The first run offers
  those of your own country, once.
- Press Ctrl+F or click **Search Atlas**. Type the start of any word in
  the name of a country or of a town with 500 people or more, or paste
  decimal coordinates such as `51.5074, -0.1278`. Accents do not matter.
  Large and near places come first. Search also finds every street of a
  country whose names you downloaded, and the streets, stations, parks, lakes
  and parts of town in a downloaded area or seen up close on the **Drawn**
  map. Enter selects the first
  match. Use the arrows to browse. **Cities** and **Countries** list the
  largest ones. Escape or a click on the map closes the results.
- **Bookmark** adds a result to **Saved**. Press it again to remove it.
  **Recent** lists the last twelve places you chose from a search or list. The
  target button above the zoom controls returns to the selected place, or to
  the world view when nothing is selected.
- Click the map to add a stop, or use **Add stop** or Enter on the map to
  mark the center. The trip starts at the green disc and ends at the pin. A
  stop on a city takes its name. Drag a stop to move it.
  Undo or Backspace removes the last one.
- **Trip** lists the stops with the distance from the one before. Move a
  stop with the arrow buttons or Ctrl+Up and Ctrl+Down, and remove it with
  Delete. **Save** writes a GPX route that navigation devices and other maps
  read. **Open** or a file on the command line brings one back. **Line** joins
  the stops directly, along great circles.
- **Walk** and **Cycle** in the same panel follow the streets, with the
  distance, the time and every turn. Choose a turn to see it on the map. The
  first time, a button downloads the roads of the region and the program that
  reads them, 58 MB for Cambridgeshire. After that it works without a
  connection. **Offline** lists the roads you have and deletes them.
- To get directions, click the map twice, or right-click it for **Directions
  from here** and **Directions to here**. A search result has **Directions**
  as well, and then a click or another search sets the start.
- Right-click the map also to add or remove a stop, center the map or copy the
  coordinates of that point.
- Bookmarks, the trip, the view, the downloaded areas and roads and the
  names you have seen are kept in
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
For the **Drawn** map and for downloads, Atlas requests tiles from
[OpenFreeMap](https://openfreemap.org/), which receives your IP address and
which tiles you ask for. Its data may be kept, unlike OpenStreetMap's
pictures, so only this map can be downloaded.

A tile holds shapes and names instead of a picture, as
[Mapbox vector tiles](https://github.com/mapbox/vector-tile-spec) in the
[OpenMapTiles schema](https://openmaptiles.org/schema/).
`Shapes.cpp` reads one and `Cartography.cpp` draws it with Direct2D into the
same 256-pixel tiles that the pictures come in, on the same two workers. The
shapes end at level 14. Closer levels draw a smaller piece larger, so the map
stays sharp down to house numbers. A name that crosses the edge of a tile is
placed alike by both neighbors.

A download holds every level of the area in `offline.db`, a SQLite database
that Windows' own `winsqlite3` reads and writes. It keeps to what OpenFreeMap
allows for one that a user starts: up to 3,000 tiles and 50 MB, four at a
time. Tiles younger than 30 days are not asked for again, and areas share
the ones they have in common. The file also keeps the names of the last 2,000
tiles of level 14 that you looked at on the **Drawn** map. Delete it to forget
them all. **Streets** falls back to a downloaded area
when its server does not answer.

To use another server, set `COMPOSIA_ATLAS_SHAPE_URL` to the HTTPS address of
its TileJSON, or to a template with `{z}`, `{x}` and `{y}`. A local server
works as above.

## Directions

[Valhalla](https://github.com/valhalla/valhalla) finds the way, an open-source
route finder under the MIT license. It runs on your computer, so your stops go
nowhere. Atlas has none of it built in. **Get Valhalla and the roads** in the
**Trip** panel fetches two things:

- The Windows programs of Valhalla 3.9.3, 22 MB, from the
  [Python package](https://pypi.org/project/pyvalhalla/3.9.3/) that its makers
  publish. Atlas takes only the file with the SHA-256 hash it knows and
  needs no Python.
- The roads around your stops, from
  [Geofabrik](https://download.geofabrik.de/), as an extract of OpenStreetMap,
  © OpenStreetMap contributors, under the
  [Open Database License](https://opendatacommons.org/licenses/odbl/). Atlas
  picks the smallest region that holds every stop.

Both servers receive your IP address, and Geofabrik which region you ask for.
Valhalla then prepares the roads once. It leaves one processor thread free, runs
below other programs and gets at most three quarters of the memory. Measured
on a laptop with two cores:

| Region | Download | Preparing | On disk | Memory |
|---|---:|---:|---:|---:|
| Cambridgeshire | 35 MB | 30 s | 55 MB | 0.3 GB |
| Greater London | 131 MB | 2 min | 178 MB | 1.1 GB |
| New York State | 501 MB | 7 min | 707 MB | 2.4 GB |

Everything lies in `navigation` beside the bookmarks. Atlas starts the program
for each question, which takes about 0.4 s, and nothing keeps running in
between. To bring the roads up to date, delete the region and get it again.

`regions.bin` has the borders and sizes of 515 regions up to 1 GB. All stops
have to lie in one of them. There is no driving yet: without more data about
speed limits, Valhalla's times for cars mostly come out far too short.

`Navigator.cpp` downloads, prepares and asks. `Regions.cpp` also writes a
tiny map file with one country in it, since an extract does not say where it
lies, and the side of the road and the rules for bicycles depend on it.
`valhalla.json` has Valhalla's own default settings.

## Map data

The [Natural Earth](https://www.naturalearthdata.com/about/terms-of-use/)
1∶50 million data is in the public domain. The embedded resource contains
242 countries and territories, 412 lakes and 1,251 populated places. Names
and boundaries reflect this edition. Coordinates are rounded to 16 bits on
each axis. Distances and borders are approximate.

The towns come from [GeoNames](https://www.geonames.org/), under
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/): 237,941 places of
500 people or more, with their state or region. They take 2.4 MB in
`towns.bin`. Each distinct name is there once, sorted and without the
letters it shares with the one before, and positions take only the bits they
need. A worker opens the file in about 200 ms when you first use the search,
and sorts all words by the text that starts there. From then on the names that
match lie side by side, and every letter searches the whole world and the
streets of Great Britain in one to three milliseconds.

The checked-in `earth.bin` builds with the Windows resource compiler. To
reproduce it, run `node examples/atlas/pack.mjs` from the repository root
with Node 22 or later. This downloads three
[GeoJSON files from v5.1.2](https://github.com/nvkelso/natural-earth-vector/tree/v5.1.2/geojson)
and verifies their SHA-256 hashes. Pass a directory of those files as the
first argument to regenerate offline.

The street names of a country are a file in the same form, `GB.names` for
example, from a
[release of this repository](https://github.com/BehroozRezvani/Composia/releases/tag/atlas-names-1).
GitHub receives your IP address and which country you ask for, and only when
you press the button. `packs.txt` lists the size and SHA-256 hash of each, and
Atlas takes nothing else. They come from the
[OSMNames](https://github.com/OSMNames/OSMNames) export of OpenStreetMap from
December 2022, so newer streets are missing, and are available under the
[Open Database License](https://opendatacommons.org/licenses/odbl/),
© OpenStreetMap contributors. To use another server, set
`COMPOSIA_ATLAS_NAMES_URL` to an HTTPS address with `{country}` in it.

To update the towns, build `composia-atlas-pack`, unpack
[`cities500.zip`](https://download.geonames.org/export/dump/) and download
`admin1CodesASCII.txt` from the same place. Then run
`composia-atlas-pack towns cities500.txt admin1CodesASCII.txt examples/atlas/towns.bin`.
For the streets, pipe the unpacked `planet-latest_geonames.tsv` of an
OSMNames release into `composia-atlas-pack streets <folder>`, which writes the
files and prints `packs.txt`. A new edition needs a new release name in
`Gazetteer.cpp`. `composia-atlas-pack regions` makes `regions.bin` from
Geofabrik's `index-v1.json`, a line with the name and the bytes of each region,
and GeoNames' `countryInfo.txt`.
