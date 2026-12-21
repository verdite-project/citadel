#!/usr/bin/env python3
"""Compare native model draws with the scene renderer's PS2 draw path over consecutive vblanks.

    python tools/native_motion.py --out DIR --disc ISO [--exe EXE]
           [--cases walk,area_10,boatman|all|list] [--scale 1] [--frame-rate 60] [--at FIRST:LAST]

Both runs use the same fixed clock, scripted controls, and fresh memory cards. The PNGs are compared at their
original resolution. The default stretch surrounds a turn (or a pause menu opening). Use repeated --at ranges
to cover other events. Headless captures contain one image per vblank at all requested rates. Verifying the extra
presentation phases above 60 Hz requires a window.
"""

import argparse
import concurrent.futures
import csv
from pathlib import Path
import re
import sys

import numpy as np
from PIL import Image

import motion_compare
import sta_runs


MODELS = re.compile(r"(\d+) native model passes")
BETWEENS = re.compile(r"(\d+) pictures between;")


def vblank_range(spec):
    try:
        first, last = map(int, spec.split(":"))
        if 1 <= first <= last:
            return range(first, last + 1)
    except ValueError:
        pass
    raise argparse.ArgumentTypeError("expected an inclusive FIRST:LAST range of positive vblanks")


def vblanks(case, requested, length, start):
    if requested:
        return sorted({v for span in requested for v in span})
    if case == "boatman":
        return list(range(start, start + length))
    event = 6200 if case == "walk" else start + (100 if case.startswith("menu_") else 20)
    return list(range(event - 4, event - 4 + length))


def read_picture(folder, vblank):
    with Image.open(folder / f"frame_{vblank:06d}.png") as image:
        return np.asarray(image.convert("RGB"), dtype=np.int16)


def off_pixels(residual, delta):
    return np.abs(residual).max(axis=2) > delta


def local_peak(mask, tile):
    """The most affected tile, including the smaller tiles at the picture's edges."""
    height, width = mask.shape
    ys = np.arange(0, height, tile)
    xs = np.arange(0, width, tile)
    counts = np.add.reduceat(np.add.reduceat(mask, ys, axis=0), xs, axis=1)
    areas = np.outer(np.diff(np.append(ys, height)), np.diff(np.append(xs, width)))
    fractions = counts / areas
    y, x = np.unravel_index(fractions.argmax(), fractions.shape)
    return float(fractions[y, x] * 100), int(xs[x]), int(ys[y])


def measure(native, ps2, samples, args):
    rows = []
    previous_vblank = None
    previous_residual = None
    for vblank in samples:
        a, b = read_picture(native, vblank), read_picture(ps2, vblank)
        if a.shape != b.shape:
            raise ValueError(f"vblank {vblank} dimensions differ ({a.shape[1::-1]} vs {b.shape[1::-1]})")
        residual = a - b
        mask = off_pixels(residual, args.delta)
        tile, x, y = local_peak(mask, args.tile * args.scale)
        row = dict(vblank=vblank, width=a.shape[1], height=a.shape[0], off=float(mask.mean() * 100),
                   mean=float(np.abs(residual).mean()), tile=tile, tile_x=x, tile_y=y,
                   temporal=None, temporal_tile=None, temporal_tile_x=None, temporal_tile_y=None)
        if previous_vblank is not None and previous_vblank + 1 == vblank:
            temporal = off_pixels(residual - previous_residual, args.delta)
            peak, x, y = local_peak(temporal, args.tile * args.scale)
            row.update(temporal=float(temporal.mean() * 100), temporal_tile=peak, temporal_tile_x=x, temporal_tile_y=y)
        rows.append(row)
        previous_vblank, previous_residual = vblank, residual
    return rows


def contact_sheet(folder, row, temporal, delta):
    vblank = row["vblank"]
    a = read_picture(folder / "native", vblank)
    b = read_picture(folder / "ps2", vblank)
    residual = a - b
    suffix = "spatial"
    if temporal:
        residual -= read_picture(folder / "native", vblank - 1) - read_picture(folder / "ps2", vblank - 1)
        suffix = "temporal"
    marked = a.copy()
    marked[off_pixels(residual, delta)] = (255, 0, 0)
    path = folder / f"{suffix}_{vblank:06d}.png"
    Image.fromarray(np.concatenate((a, b, marked), axis=1).astype(np.uint8)).save(path)
    return path.name


def play(args, name, case):
    area, presses, first, _last = case
    samples = vblanks(name, args.at, args.length, first)
    folder = args.out / name
    folder.mkdir()
    modes = {}
    for mode in ("native", "ps2"):
        capture = folder / mode
        capture.mkdir()
        script = ["--start-area", str(area)] if area is not None else []
        if name == "boatman":
            # Board the ferry at its initial dock, facing the ferryman. A portable
            # quick save taken aboard cannot restore the moving boat's position.
            script += ["--place", "4880:2285,-300,-16380,0"]
        log = sta_runs.run(args.exe, args.disc, samples[-1] + 2,
                           ["--renderer", "scene", "--draw", mode, "--scale", str(args.scale),
                            "--frame-rate", str(args.frame_rate), "--dump-frames", str(capture),
                            "--dump-at", ",".join(map(str, samples))] + script + sta_runs.presses(presses) + args.extra,
                           log_path=folder / f"{mode}.log")
        missing = [v for v in samples if not (capture / f"frame_{v:06d}.png").is_file()]
        if missing:
            raise ValueError(f"{name} {mode} missing {len(missing)} dumps starting at vblank {missing[0]}")
        models = MODELS.search(log)
        betweens = BETWEENS.search(log)
        modes[mode] = (int(models[1]) if models else 0, int(betweens[1]) if betweens else 0)
    rows = measure(folder / "native", folder / "ps2", samples, args)
    with (folder / "frames.csv").open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=rows[0])
        writer.writeheader()
        writer.writerows(rows)
    return name, rows, modes


def describe_peak(rows, metric):
    measured = [row for row in rows if row[metric] is not None]
    if not measured:
        return "—"
    worst = max(measured, key=lambda row: row[metric])
    return f"{worst[metric]:.3f}% at {worst['vblank']}"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--disc")
    parser.add_argument("--exe")
    parser.add_argument("--cases", default="walk,area_10")
    parser.add_argument("--scale", type=int, choices=range(1, 7), default=1)
    parser.add_argument("--frame-rate", type=int, default=60)
    parser.add_argument("--at", type=vblank_range, action="append", help="compare every vblank in FIRST:LAST, inclusive")
    parser.add_argument("--length", type=int, default=32, help="length of the default stretch")
    parser.add_argument("--jobs", type=int, default=1)
    parser.add_argument("--delta", type=int, default=8, help="a pixel is affected above this channel difference")
    parser.add_argument("--tile", type=int, default=64, help="tile size in GS pixels at scale 1")
    parser.add_argument("--max-off", type=float, default=0.7)
    parser.add_argument("--max-tile", type=float, default=20.0)
    parser.add_argument("--max-temporal", type=float, default=1.4)
    parser.add_argument("--max-temporal-tile", type=float, default=35.0)
    parser.add_argument("--top", type=int, default=4, help="contact sheets for the worst spatial and temporal frames")
    parser.add_argument("extra", nargs="*")
    args = parser.parse_args()
    cases = motion_compare.cases()
    # During dialogue the covering under the eyes has negative vertex alpha.
    cases["boatman"] = (22, sta_runs.NEW_GAME + ["5130:circle", "5210:circle", "5450:circle"], 5584, 5615)
    if args.cases == "list":
        print("\n".join(cases))
        return 0
    names = list(cases) if args.cases == "all" else list(dict.fromkeys(args.cases.split(",")))
    for name in names:
        if name not in cases:
            parser.error(f"unknown case {name!r} (see --cases list)")
    if args.out is None:
        parser.error("--out is required for captures")
    if args.frame_rate != 30 and not 60 <= args.frame_rate <= 360:
        parser.error("--frame-rate must be 30 or between 60 and 360")
    if min(args.length, args.jobs, args.tile) <= 0 or args.top < 0 or not 0 <= args.delta < 255:
        parser.error("--length, --jobs and --tile must be positive, --top non-negative, and --delta in 0..254")
    limits = {"off": args.max_off, "tile": args.max_tile,
              "temporal": args.max_temporal, "temporal_tile": args.max_temporal_tile}
    if any(not 0 <= limit <= 100 for limit in limits.values()):
        parser.error("percentage limits must be in 0..100")
    args.exe = str(Path(args.exe or sta_runs.find_exe()).resolve(strict=True))
    args.disc = str(Path(sta_runs.find_disc(args.disc)).resolve(strict=True))
    args.out = args.out.resolve()
    args.out.mkdir(parents=True, exist_ok=True)
    for name in names:
        if (args.out / name).exists():
            parser.error(f"{args.out / name} already exists; use a fresh case directory")

    tile = args.tile * args.scale
    lines = [
        "# Native model motion comparison", "",
        f"Scene renderer with native and PS2 draws, scale {args.scale}, requested rate {args.frame_rate}.",
        "Headless captures sample one image per vblank. Additional presentation phases above 60 Hz need a window.", "",
        f"An affected pixel differs by more than {args.delta} in any RGB channel. The local peak uses {tile}×{tile} "
        "rendered pixel tiles. Temporal error measures how much the difference between the two paths changes from the "
        "previous vblank. Each case includes the full-resolution sequence, run logs and frame-level CSV.", "",
        "| Case | Resolution | Frames | Native model passes | Between pictures (native / PS2) | Full frame | Tile | "
        "Temporal | Temporal tile |", "|---|---|---:|---:|---:|---:|---:|---:|---:|",
    ]
    clips = []
    exceeded = []
    missing_native = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for name, rows, modes in pool.map(lambda n: play(args, n, cases[n]), names):
            models, native_betweens = modes["native"]
            _, ps2_betweens = modes["ps2"]
            if not models:
                missing_native.append(name)
            sizes = ", ".join(sorted({f"{row['width']}×{row['height']}" for row in rows}))
            peaks = " | ".join(describe_peak(rows, metric) for metric in limits)
            summary = (f"| {name} | {sizes} | {len(rows)} | {models} | {native_betweens} / {ps2_betweens} | {peaks} |")
            print(summary, flush=True)
            lines.append(summary)
            for metric, limit in limits.items():
                failures = [r for r in rows if r[metric] is not None and r[metric] > limit]
                if failures:
                    exceeded.append(f"- {name} {metric} exceeded {limit:g}% on {len(failures)} frames, "
                                    f"peaking at {describe_peak(failures, metric)}.")
            clips.extend((name, r) for r in rows)

    if missing_native:
        exceeded.extend(f"- {name} recorded zero native model passes." for name in missing_native)
    lines += ["", "## Thresholds", ""]
    lines += exceeded or ["The measured peaks stayed within the configured limits."]
    lines += ["", "## Contact sheets", "", "Native, PS2, and native with affected pixels in red.", ""]
    for metrics in (("off", "tile"), ("temporal", "temporal_tile")):
        global_metric, local_metric = metrics
        temporal = global_metric == "temporal"
        ranked = sorted((entry for entry in clips if entry[1][global_metric] is not None),
                        key=lambda entry: max(entry[1][metric] / max(limits[metric], 1e-9) for metric in metrics),
                        reverse=True)
        for name, row in ranked[:args.top]:
            sheet = contact_sheet(args.out / name, row, temporal, args.delta)
            lines.append(f"- {name} vblank {row['vblank']} with {row[global_metric]:.3f}% full-frame and "
                         f"{row[local_metric]:.3f}% peak tile error. [{sheet}]({name}/{sheet})")
    report = args.out / "report.md"
    report.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(report)
    return int(bool(exceeded))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as error:
        sys.exit(f"native_motion: {error}")
