# Drawing benchmarks on Windows 11 x64

Build the Release targets with `./scripts/build.ps1 -Preset release -Benchmarks`.
Run the three workloads separately on the same machine with a quiet desktop.
Each command discards one fresh process per backend, then interleaves 11 more
in seeded order. Use `--rounds N` to change the number of measured processes.
The CSV records each process. The console reports the median of each column.

```powershell
python benchmarks/run.py out/build/release/benchmarks out/verified.csv
python benchmarks/run.py out/build/release/benchmarks out/throughput.csv --throughput
python benchmarks/run.py out/build/release/benchmarks out/present.csv --present
```

The first two workloads use an inactive desktop. Composia commits every
surface update in both, as it would after dispatching a window message.
The original verified workload includes synchronous pixel readback in every
timed frame and samples private committed bytes after frame 13.

## Completed drawing throughput

`--throughput` repaints the same offscreen image in batches of 15 frames.
The timer includes drawing and one completion wait per batch. GDI calls
`GdiFlush`. The Direct3D paths submit a `D3D11_QUERY_EVENT` on the immediate
context, flush, then wait for the event. After the timer stops, the runner
reads and verifies the last pixel sample. The odd batch length makes its
expected color alternate. A mismatch or timeout fails the run.

The first 120 frames warm the renderer. Throughput is 480 frames divided by
total timed seconds. The p50 and p95 describe the per-frame **averages** of
32 batches. They cannot tell you how long a particular frame took to present.
Private committed bytes are sampled after every 120 frames through frame 600.

## Window presentation and memory

`--present` opens one nonactivating, topmost 640 × 360 window at a time on
the active primary display. Keep it uncovered and the desktop unlocked.
Use an unrotated display with standard SDR colors. Each backend repaints
all 96 cells, varying only an 8 × 8 marker to avoid flashing the window.
GDI blits a memory bitmap to the HWND, Direct2D uses a hardware HWND render
target, and Composia draws and commits its window target.

A separate observer uses DXGI Desktop Duplication. It reads only the marker
pixel back to the CPU and saves no images. It waits for the expected color
before requesting another frame. An inaccessible desktop, covered marker
or color conversion can prevent verification and fail the run.

`first_present_ms` starts just before process creation. Subsequent samples
start just before posting a redraw request. Both end at the matching desktop
image's [LastPresentTime](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_2/ns-dxgi1_2-dxgi_outdupl_frame_info).
This measures desktop composition, including message scheduling and refresh
cadence. It excludes physical panel response. The observer can affect pacing
and multiple desktop updates can be coalesced before observation.

After the first presentation, 30 redraws warm the window and 120 more supply
latency samples. The observer records the renderer's private committed bytes
every 30 redraws. Compare the last few checkpoints to check for a plateau
before quoting steady-state memory. These figures exclude the observer
process and do not measure dedicated GPU memory.

## Historical verified results

The run below predates per-frame Composia commits. Rerun all three backends
locally for a like-for-like comparison with current code.

Each executable initializes one graphics backend, paints the same 640 × 360 image
with 96 colored rectangles, and reads a changing pixel back to the CPU. The two
Direct2D paths draw on GPU-backed surfaces. GDI draws into a memory bitmap.

| Backend | Startup to first verified frame | Private memory | Executable | Frame p50 | Frame p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Composia Composition surface | 240.8 ms | 55.48 MiB | 312.5 KiB | 0.094 ms | 0.722 ms |
| Direct2D on D3D11 | 236.4 ms | 55.32 MiB | 197.0 KiB | 0.060 ms | 0.230 ms |
| Win32 GDI | 22.1 ms | 1.84 MiB | 194.5 KiB | 0.131 ms | 0.136 ms |

GDI had the lowest startup time and memory use on this workload. Direct2D had
the fastest median redraw. Composia's median redraw fell between the other two
and its 95th percentile was the highest. The Composition path copies the sampled
pixel out of its surface atlas before the common GPU staging read. Applications
that keep their output on the GPU avoid this synchronous readback.

**Environment.** November 20, 2026. Windows 11 Pro 26H2 build 26300.9974, Ryzen 9
5900X, GeForce RTX 3090 driver 32.0.16.2124, clang-cl 21.1.1, x64 Release,
static CRT. The measured source is commit `fda7457`. [Per-process results](windows11-x64.csv)

A [device creation investigation](d3d11-device-startup.md) isolates two
driver-initiated operations on this machine before the first draw.

**Method.** The driver uses one inactive desktop and a seeded, interleaved order.
It discards one fresh process per backend and measures 11 more. Startup spans
process creation through validation of the first rendered pixel with a warm
filesystem cache. Private committed bytes are sampled after 12 additional
frames. Executable size excludes OS DLLs, graphics drivers, and symbols. Each
process times 120 further full repaints with QueryPerformanceCounter, including
completion and pixel validation. The table gives medians across processes,
including the median of each process's p95. It describes offscreen drawing on
one machine. Window presentation latency, animation throughput, cold boot,
GPU memory, and complete editor startup require different measurements.

## Headless list interaction

With controls enabled, run the interaction benchmark from the repository root.

```powershell
.\scripts\build.ps1 -Preset release -Benchmarks
.\out\build\release\benchmarks\bench-Interaction.exe
```

The synthetic inbox has a million rows, a 24 DIP separator every 50 rows and
72 DIP messages. A 380 × 720 DIP viewport starts halfway down the list. The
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
