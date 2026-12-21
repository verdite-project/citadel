#!/usr/bin/env python3
"""Exercise the short lighting transitions in areas 43 and 63 at 30, 60, 120 and 240 Hz.

    python tools/native_fog_test.py --out DIR [--disc ISO] [--exe EXE] [--render-size 2560x1440]

These views stay still while the light changes. Check for a transient loss of
the world, including pictures between vblanks. At common presentation times
the native GPU images must agree exactly across 60, 120 and 240 Hz.
"""
import argparse
import filecmp
import os
from pathlib import Path
import sys

from PIL import Image

import flash_find
import motion_compare
import native_motion
import sta_runs


WINDOWS = {43: range(5280, 5312), 63: range(5312, 5328)}


def capture(args, area, rate, folder):
    times = WINDOWS[area]
    script = motion_compare.cases()[f"area_{area}"][1]
    folder.mkdir(parents=True)
    log = sta_runs.run(args.exe, args.disc, times.stop + 1, [
        "--renderer", "scene", "--draw", "native", "--frame-rate", str(rate),
        "--start-area", str(area), "--render-size", args.render_size, "--widescreen=16:9",
        "--dump-frames", str(folder), "--dump-at", ",".join(map(str, times)),
        *sta_runs.presses(script)],
        log_path=folder / "run.log", env={"STA_DATA_DIR": str(folder), "STA_DUMP_PHASES": "1"})
    models = native_motion.MODELS.search(log)
    if not models or not int(models[1]) or "materials float" not in log:
        raise ValueError(f"{folder} did not exercise the native path")
    clock = native_motion.capture_clock(rate)
    expected = [f"frame_{native_motion.picture_id(t, clock)}.png"
                for v in times for t in native_motion.ticks(v, clock)]
    paths = sorted(folder.glob("frame_*.png"), key=lambda p: flash_find.order_key(p.name))
    if [p.name for p in paths] != expected:
        raise ValueError(f"{folder} has missing or unexpected presentation phases")
    size = tuple(map(int, args.render_size.split("x")))
    for path in paths:
        with Image.open(path) as frame:
            if frame.size != size:
                raise ValueError(f"{path} has size {frame.size}, expected {size}")
    return paths


def flash_peak(paths):
    # Match flash_find. At 240 Hz an entire game frame spans eight pictures.
    frames = [flash_find.load_small(p, 320) for p in paths]
    worst = (0.0, "")
    for i in range(1, len(paths) - 1):
        for gap in range(1, min(8, i, len(paths) - 1 - i) + 1):
            off, _ = flash_find.compare(frames[i - gap], frames[i], frames[i + gap])
            worst = max(worst, (off, paths[i].name))
    return worst


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--exe")
    parser.add_argument("--disc")
    parser.add_argument("--render-size", default="640x448")
    args = parser.parse_args()
    args.exe = str(Path(args.exe or sta_runs.find_exe()).resolve(strict=True))
    args.disc = str(Path(sta_runs.find_disc(args.disc)).resolve(strict=True))
    args.out = args.out.absolute()
    if os.environ.get("STA_NATIVE_MATERIALS") == "0":
        parser.error("unset STA_NATIVE_MATERIALS to test floating-point fog")
    if any((args.out / str(a)).exists() for a in WINDOWS):
        parser.error("use an output directory with no previous area captures")

    failed = False
    for area in WINDOWS:
        folder = args.out / str(area)
        for rate in (30, 60, 120, 240):
            paths = capture(args, area, rate, folder / str(rate))
            off, name = flash_peak(paths)
            print(f"Area {area} at {rate} Hz, {len(paths)} pictures, peak {off * 100:.3f}% at {name}", flush=True)
            if off >= 0.002:
                failed = True
                print(f"  Flash threshold exceeded. Inspect {folder / str(rate) / name}.")
        for rate in (60, 120):
            for path in (folder / str(rate)).glob("frame_*.png"):
                if not filecmp.cmp(path, folder / "240" / path.name, shallow=False):
                    failed = True
                    print(f"  {path} differs from the same phase at 240 Hz.")
    return int(failed)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as error:
        sys.exit(f"native_fog_test: {error}")
