# Composia Lens

Inspect a window or monitor pixel by pixel. From the repository root, run
`.\out\build\release\examples\lens\composia-lens.exe`. Choose a source with
Ctrl+O in the Windows capture picker. Lens captures nothing on launch.

![Lens ready to select a capture source](lens.png)

- Drag to pan, click a pixel to inspect it and turn the wheel to zoom.
  The arrows move one pixel, or ten with Shift. G toggles the grid.
- Press F to freeze in slot A, then F again to resume. A and B save snapshots.
  V compares them. Drag the divider or use the bracket keys to move it.
  X swaps the two slots.
- C copies HEX, Ctrl+Shift+C copies RGB and Ctrl+Alt+C copies HSL. S saves
  a swatch. Activate a history row to copy its HEX value. The last 64 colors
  stay in memory for this session.

[LensWindow.cpp](LensWindow.cpp) connects `ScreenCapture` to a
`SwapChainSurface` in a hosted visual. [LensRenderer.cpp](LensRenderer.cpp)
keeps the frames and both snapshots on the GPU. Its shader magnifies texels
and draws the grid. Only a single BGRA pixel per sample crosses back to the
CPU. The values represent the captured RGB channels, without alpha blending.

A graphics device replacement discards the snapshots and resumes live
capture if the source is still available. Pass `--warp` to run with software
rendering. [LensTests.cpp](../../tests/LensTests.cpp) checks color conversion,
navigation, pixel readback, comparison and capture of the test's own window.
