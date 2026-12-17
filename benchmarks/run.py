"""Measure fresh processes on a private desktop, or visible windows with --present."""
import argparse
import csv
import ctypes as ct
from ctypes import wintypes
from contextlib import ExitStack
from pathlib import Path
import random
import statistics
import subprocess
import sys
import tempfile
import uuid

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tests"))
from accessibility_tools import check, close_desktop, create_desktop, exit_code, start, wait


def lifecycle(directory, output, count, interval, warp, workload):
    exe = (directory / "bench-Lifecycle.exe").resolve(strict=True)
    with ExitStack() as stack:
        desktop = "ComposiaLifecycle" + uuid.uuid4().hex
        handle = create_desktop(desktop, None, None, 0, 0x10000000, None)
        check(handle)
        stack.callback(close_desktop, handle)
        args = [exe, output, count, interval, workload]
        child = start(stack, desktop, args + (["--warp"] if warp else []))
        if wait(child.process, min(0xfffffffe, 60000 + count * (interval + 1000))) != 0:
            raise TimeoutError("Lifecycle")
        code = wintypes.DWORD()
        check(exit_code(child.process, ct.byref(code)))
        if code.value:
            raise RuntimeError(f"Lifecycle exited with {code.value}")


def measure(directory, output, rounds, throughput, present):
    rng = random.Random(303)
    backends = ["Composia", "Direct2D", "Gdi"]
    rows = []
    with ExitStack() as resources, tempfile.TemporaryDirectory() as temp:
        if present:
            observer = (directory / "bench-Desktop.exe").resolve(strict=True)
            fields = ["first_present_ms", "present_p50_ms", "present_p95_ms"]
            fields += [f"private_{n}_bytes" for n in range(30, 151, 30)]
        else:
            desktop = "ComposiaBenchmark" + uuid.uuid4().hex
            handle = create_desktop(desktop, None, None, 0, 0x10000000, None)
            check(handle)
            resources.callback(close_desktop, handle)
            fields = ["startup_ms", "private_bytes", "exe_bytes", "frame_p50_ms", "frame_p95_ms"]
            if throughput:
                fields = ["frames_per_second", "batch_frame_p50_ms", "batch_frame_p95_ms"]
                fields += [f"private_{n}_bytes" for n in range(120, 601, 120)]
        for trial in range(rounds + 1):
            rng.shuffle(backends)
            for backend in backends:
                prefix = "Window" if present else ""
                exe = (directory / f"bench-{prefix}{backend}.exe").resolve(strict=True)
                result = Path(temp) / f"{backend}-{trial}.csv"
                if present:
                    subprocess.run([observer, exe, result], check=True, timeout=60)
                else:
                    with ExitStack() as process:
                        child = start(process, desktop, [exe, result] + (["--throughput"] if throughput else []))
                        if wait(child.process, 60000) != 0:
                            raise TimeoutError(backend)
                        code = wintypes.DWORD()
                        check(exit_code(child.process, ct.byref(code)))
                        if code.value:
                            raise RuntimeError(f"{backend} exited with {code.value}")
                values = result.read_text().strip().split(",")
                if not throughput and not present:
                    values.insert(2, exe.stat().st_size)
                sample = [int(v) if k.endswith("_bytes") else float(v) for k, v in zip(fields, values, strict=True)]
                if trial:
                    rows.append([trial, backend, *sample])
    with output.open("w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["trial", "backend", *fields])
        writer.writerows(rows)
    print("backend", *fields)
    for backend in sorted(backends):
        samples = [row[2:] for row in rows if row[1] == backend]
        print(backend, *(round(statistics.median(column), 4) for column in zip(*samples)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="Release benchmarks binary directory")
    parser.add_argument("output", type=Path)
    parser.add_argument("--rounds", type=int, default=11)
    workload = parser.add_mutually_exclusive_group()
    workload.add_argument("--lifecycle", type=int, metavar="SAMPLES", help="Measure window lifetime or repeated input")
    workload.add_argument("--throughput", action="store_true", help="Time completed batches, validating outside the timer")
    workload.add_argument("--present", action="store_true", help="Measure visible windows on the active desktop")
    parser.add_argument("--interval", type=int, default=100, help="Milliseconds between samples")
    parser.add_argument("--warp", action="store_true", help="Use WARP for the lifecycle run")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--recover-every", type=int, help="Simulate device loss every N windows (default 100), or 0 to disable")
    mode.add_argument("--transient", action="store_true", help="Measure early teardown, idle and live commits")
    mode.add_argument("--typing", action="store_true", help="Type into one editor with its text provider active")
    args = parser.parse_args()
    if args.lifecycle is not None:
        if not (1 <= args.lifecycle <= 2147483647 and 1 <= args.interval <= 2147483647):
            parser.error("Use positive 32-bit sample counts and intervals")
        recover_every = 100 if args.recover_every is None else args.recover_every
        if not 0 <= recover_every <= 2147483647:
            parser.error("Use zero or a positive 32-bit recovery interval")
        workload = "--transient" if args.transient else "--typing" if args.typing else recover_every
        lifecycle(args.directory, args.output, args.lifecycle, args.interval, args.warp, workload)
    else:
        if args.rounds < 1 or args.warp or args.recover_every is not None or args.transient or args.typing:
            parser.error("Use positive rounds and specify --warp, --typing, --transient and --recover-every only with --lifecycle")
        measure(args.directory, args.output, args.rounds, args.throughput, args.present)
