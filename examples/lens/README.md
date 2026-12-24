# Composia Lens

Magnify, measure and pick colors from a window or the screen. From the repository root,
run `.\out\build\release\examples\lens\composia-lens.exe`. Lens captures nothing until you
choose.

![Lens magnifying a stop on Atlas's map](lens.png)

- **Choose** opens the Windows capture picker for one window or monitor (Ctrl+O).
- **Follow** magnifies whatever is under the pointer, on any monitor, while you work in
  other programs (P). Ctrl+Alt+Space freezes and resumes from anywhere. Move the pointer
  over Lens to hold the picture and use the controls.
- Drag to pan, click a pixel to inspect it and turn the wheel to zoom. The arrows move one
  pixel, or ten with Shift. G toggles the grid.
- Shift-drag, or **Measure** (M), draws a rectangle and reports its size in pixels.
- F, or Space on the picture, freezes it in slot A and resumes. A and B store frames. V
  compares them side by side, with the contrast between the two pixels and its WCAG grade.
  Drag the divider or use the bracket keys to move it. X swaps the slots.
- C copies HEX, Ctrl+Shift+C copies RGB and Ctrl+Alt+C copies HSL. S keeps a color. The
  last 64 stay in `%LOCALAPPDATA%\Composia\Lens`. **Export** writes them as text, CSS or a
  GIMP palette.
- Ctrl+S saves the frame on view as a PNG.

## How it is built

| Source | What it shows |
| --- | --- |
| [LensWindow.cpp](LensWindow.cpp) | `ScreenCapture`, the system picker, device loss and commands |
| [Viewport.cpp](Viewport.cpp) | A `SwapChainSurface` in a `HostedVisual`, with a composition shape over it |
| [LensRenderer.cpp](LensRenderer.cpp) | A Direct3D shader that magnifies texels and draws the grid |
| [Panels.cpp](Panels.cpp) | Renderers for the controls and the list of colors |
| [LensModel.cpp](LensModel.cpp) | Zoom, slots, measuring and history without any graphics |

Frames and both slots stay on the GPU. A capture event wakes the window for each new frame,
and a still or frozen picture leaves it asleep. Following the pointer needs no timer either:
moving it changes the screen. Lens then draws only when the pixels in view differ, or its
own drawing would keep the capture going. Sampling reads back one pixel. Saving an image
reads back the frame, and a worker thread encodes it.

The values are the captured RGB channels, without alpha. Replacing the graphics device
discards the stored frames and resumes live capture if the source is still there. Pass
`--warp` for software rendering. [LensTests.cpp](../../tests/LensTests.cpp) checks color
conversion, navigation, pixel readback, the files and a capture of the test's own window.
