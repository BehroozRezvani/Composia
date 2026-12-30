# Drawing benchmarks on Windows 11 x64

## Window presentation and memory

On the Intel HD Graphics 5500, all three backends took about **16 ms**
to show a redraw on the desktop.
Win32 GDI showed the first frame sooner and used the least private memory.
The small differences in median redraw time fall within the variation across runs.

| Metric | Composia | Direct2D | Win32 GDI |
| --- | ---: | ---: | ---: |
| Launch to first frame | 149.60 ms | 136.17 ms | 92.73 ms |
| Redraw p50 | 15.80 ms | 15.93 ms | 15.97 ms |
| Redraw p95 | 16.44 ms | 16.83 ms | 17.32 ms |
| Private memory after 150 redraws | 11.08 MiB | 10.52 MiB | 1.96 MiB |

All three tests ran on December 17, 2026 using an Intel Core i5-5200U
with Intel HD Graphics 5500 and Windows 11 Pro build 26300. The x64 Release
build used clang-cl 23.1.7 and [Composia `0d17a04`](https://github.com/BehroozRezvani/Composia/commit/0d17a04bfbf6a2ec7e4e78c0766b08927f83d6e1).

Each result is the median across 11 fresh processes per backend. For p50 and
p95, each process first reports its own median and 95th percentile. All
workloads repaint 96 rectangles in a 640 × 360 pixel area. Memory is private
committed memory in the renderer process. It excludes the observer process
and dedicated GPU memory.

The window test times each redraw from posting the request to the desktop
update showing the expected pixel. The first frame is timed from just before
launch. A separate DXGI Desktop Duplication observer checks an 8 × 8 marker
and uses the matching image's [LastPresentTime](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_2/ns-dxgi1_2-dxgi_outdupl_frame_info).
This includes scheduling and display refresh cadence. It excludes physical
panel response. The observer waits for each update before requesting another,
so its pacing and coalesced desktop updates can affect the result.

GDI blits a memory bitmap to the window. Direct2D uses a hardware HWND render
target. Composia draws and commits a Composition window target. Only the
marker changes color, to avoid flashing the window. After the first frame,
each process warms up for 30 redraws and times 120 more. The median private
memory for each backend stayed the same at redraws 90, 120 and 150.

[Window presentation measurements (CSV)](2026-12-17/present.csv)

## Completed drawing throughput

Direct2D completed the most offscreen frames per second on this machine.
This test lets the renderer work through a batch without waiting for a
visible desktop update after each frame.

| Metric | Composia | Direct2D | Win32 GDI |
| --- | ---: | ---: | ---: |
| Frames per second | 1,015 | 2,188 | 1,456 |
| Batch average per frame, p50 | 0.924 ms | 0.361 ms | 0.551 ms |
| Batch average per frame, p95 | 1.667 ms | 0.985 ms | 1.222 ms |
| Private memory after 600 frames | 16.39 MiB | 9.91 MiB | 1.73 MiB |

After 120 warm-up frames, each process times 32 batches of 15 frames.
Throughput is 480 frames divided by total timed seconds. The percentiles
describe **batch averages**. They do not measure individual frame latency.

The timer includes one completion wait per batch. GDI calls `GdiFlush`.
The Direct3D paths submit a `D3D11_QUERY_EVENT` on the immediate context,
flush and wait for the event. After the timer stops, the runner reads and
checks a pixel from the final frame. Its expected color alternates between
batches. The runner samples memory every 120 frames.

Throughput varied across launches. For example, Composia ranged from
155 to 1,267 frames per second. Compare repeated runs under similar load.

[Offscreen throughput measurements (CSV)](2026-12-17/throughput.csv)

## Synchronous pixel readback

This offscreen test includes the cost of reading a changing pixel back to
the CPU **on every frame**. GDI reads directly from its memory bitmap.
Both GPU paths wait for a staging copy. Composia also copies the pixel
out of its Composition surface atlas.

| Metric | Composia | Direct2D | Win32 GDI |
| --- | ---: | ---: | ---: |
| Launch to first verified frame | 202.27 ms | 166.47 ms | 70.42 ms |
| Draw and read p50 | 0.874 ms | 0.532 ms | 0.362 ms |
| Draw and read p95 | 5.665 ms | 1.753 ms | 0.883 ms |
| Private memory after 13 frames | 11.70 MiB | 9.17 MiB | 1.75 MiB |
| Benchmark executable | 306.5 KiB | 200 KiB | 197 KiB |

Startup ends when the first pixel has been verified. Each process then
draws 12 more warm-up frames, samples memory once and times 120 repaints.
Executable size excludes operating system DLLs, drivers and symbols.

[Per-frame readback measurements (CSV)](2026-12-17/verified.csv)

## Reproduce the measurements

From the repository root, build the Release targets and run each workload
separately with a quiet desktop. The runner discards one process per backend,
then interleaves 11 more per backend in seeded order. Use `--rounds N` to
change the number of measured processes. Each CSV records one row per
process. A mismatched pixel or a timeout fails the run.

```powershell
.\scripts\build.ps1 -Preset release -Benchmarks
python benchmarks/run.py out/build/release/benchmarks out/present.csv --present
python benchmarks/run.py out/build/release/benchmarks out/throughput.csv --throughput
python benchmarks/run.py out/build/release/benchmarks out/verified.csv
```

`--present` opens one topmost window at a time without taking keyboard focus.
Keep the primary display unlocked and the marker uncovered. Use an unrotated
display with standard SDR colors. The observer reads only the marker pixel
back to the CPU and saves no images. The two offscreen tests run on an
inactive desktop. Composia commits each surface update in all three tests.

## Historical verified results

The [November 2026 comparison](https://github.com/BehroozRezvani/Composia/blob/a38f4b48d0586c25f8732c75d870630c1c55479a/benchmarks/README.md)
used a Ryzen 9 5900X and a GeForce RTX 3090. It measured synchronous
readback before the benchmark committed each Composia frame. Both the
hardware and the method changed, so the two runs cannot establish a
performance trend. See the [original measurements (CSV)](windows11-x64.csv)
and [D3D11 device startup investigation](d3d11-device-startup.md).

## Headless list interaction

With controls enabled, run the interaction benchmark from the repository root.

```powershell
.\scripts\build.ps1 -Preset release -Benchmarks
.\out\build\release\benchmarks\bench-Interaction.exe
```

The synthetic inbox has a million rows, a 24 DIP separator every 50 rows and
72 DIP messages. The `replace_separators` case uses the default separator height
without a height callback. A 380 × 720 DIP viewport starts halfway down the list. The
benchmark replaces the model, changes one preview height above the viewport,
scrolls one row, moves keyboard selection, resizes and dispatches pointer moves.
It includes layout and checks the result after each timed operation.

Each CSV row reports nearest-rank p50, p95 and p99 in microseconds plus total
model callback counts over 200 samples after four warm-ups. Compare repeated
Release runs on the same machine. These CPU timings exclude painting, window
messages and GPU presentation. Only correctness checks can fail the benchmark.

## Window lifetime and input

Run the same Release build on a private desktop. This sample creates 1,000 windows
on one dispatcher with a 100 ms timer. Add `--warp` to use the software device.

```powershell
python benchmarks/run.py out/build/release/benchmarks out/lifecycle.csv --lifecycle 1000 --interval 100
```

Each window focuses an empty text box. By default every hundredth window first
simulates a device loss and verifies recovery. Use `--recover-every 0` for a
control run with the same workload and no simulated loss. The driver column
reports the active DXGI adapter type, including any fallback to software.
The edit timer covers dispatching a character
through WM_CHAR, painting the changed text and committing the composition update.
It excludes window creation, recovery and presentation. The benchmark rejects
missed edits and incomplete runs. After each window is destroyed it records
process handles, GDI and USER objects, private bytes and the graphics generation.
Compare trends after warm-up. Driver and allocator caches can outlive a window.

To isolate cleanup after short-lived windows, run two cycles on the same device.

```powershell
python benchmarks/run.py out/build/release/benchmarks out/transient.csv --lifecycle 4400 --interval 1 --warp --transient
```

Here the count is timer samples. Each 2,200-sample cycle destroys 2,000 painted
windows before the message loop commits, idles for 100 ticks, then commits each
of 100 frames while its window is still alive. The phase replaces edit time.
Compare handles, GDI and USER counts and private bytes at the end of each phase
across cycles. Idle time alone may leave work pending. Use elapsed time from the
CSV because timer granularity can exceed the requested interval.

To measure repeated input in one focused window, run the typing workload.

```powershell
python benchmarks/run.py out/build/release/benchmarks out/typing.csv --lifecycle 4096 --interval 1 --typing
```

The benchmark holds a UI Automation TextPattern for the lifetime of the editor
and checks the complete text during each timed paint. After every 64 characters
it reads the document through that pattern outside the timing interval. It
then clears the text and undo history before the next edit. The first column
counts edits. No device loss is simulated.

While the editor is live, `heap_allocated` and `heap_committed` report bytes
in use and bytes committed on the default process heap. These exclude other
heaps and GPU memory. Compare slopes after warm-up on the same Windows build.
Rich Edit and UI Automation can also retain allocations. A rising total alone
does not identify the owner.
