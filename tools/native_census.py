#!/usr/bin/env python3
"""Measure native draw coverage on the motion tour, with an isolated profile per case.

Use --strict to fail on packet draws, GS memory reads or missing model
batches in any case, and on a material taken from GS registers anywhere
in the run, its movies, menus and loads included.
"""
import argparse
import concurrent.futures
import csv
from pathlib import Path
import re
import sys

import motion_compare
import sta_runs


COUNTS = {
    "models": "model batches drawn from records",
    "particles": "active billboards drawn from records",
    "volumes": "shadow volumes drawn from records",
    "shadow_passes": "explicit shadow passes",
    "layers": "screen passes drawn from records",
    "ui": "2D batches drawn from records",
    "model_fallback": "model batches falling back to VU1",
    "particle_fallback": "billboards falling back to VU1",
    "shadow_fallback": "shadow volumes falling back to VU1",
    "ui_fallback": "2D packet fallback batches",
    "material_fallback": "model and particle materials needing GS state",
    "texture_fallback": "model batches needing GS texture",
    "gif_primitives": "GIF primitives received by scene",
    "gs_bytes": "total GS bytes read by scene",
    "gs_replay_bytes": "GS bytes copied for interpolated pictures",
    "ui_compat": "UI triangles using compatibility materials",
    "ui_mismatches": "UI material mismatches",
    "world_fallback": "world draws using compatibility materials",
    "bytes_skipped": "texture bytes skipped",
}
GATES = [k for k in COUNTS if k.endswith("_fallback")] + ["gif_primitives", "gs_bytes", "ui_mismatches", "vu_runs",
                                                          "run_fallback"]
# The renderer's own count at the end of a run, from the first vblank on: the census starts once play does
RUN_MATERIALS = re.compile(r"(?:model|light map|particle|UI) materials: \d+ native, (\d+) fallback, (\d+) mismatches")


def run_fallback(log):
    found = RUN_MATERIALS.findall(log)
    if len(found) != 4:
        raise RuntimeError(f"{len(found)} of the 4 counts of materials in the log")
    return sum(int(fallback) + int(mismatches) for fallback, mismatches in found)


def read_counts(counts, log):
    """What a run drew and what it left to the PS2's way: its census file and its log"""
    with counts.open() as f:
        rows = {r[0]: int(r[1]) for r in csv.reader(f, delimiter="\t") if r and not r[0].startswith("#")}
    found = {key: rows[source] for key, source in COUNTS.items()}
    found["vu_runs"] = sum(n for label, n in rows.items() if label.startswith("VU1 0x")) + rows["VU1 runs at another start"]
    found["run_fallback"] = run_fallback(log)
    return found


def left_to_ps2(row):
    """The counts that must be zero and are not"""
    return [f"{k}={row[k]}" for k in [*GATES, "ui_compat"] if row[k]]


def run_case(args, item):
    name, (area, script, first, last) = item
    folder = args.out / name
    folder.mkdir(parents=True, exist_ok=True)
    # Areas 52 and 64 can already be on the game-over screen at IN_AREA.
    # Include the entry to the map as well as the final menus in their rows.
    if name in ("area_52", "area_64"):
        first = 4460
    counts = folder / "census.tsv"
    times = [first + 35, first + 161, first + 380, last - 1] if area else [5601, 6201, 6208, 6210, 6300, 7001, 7501]
    options = ["--draw", "native", "--renderer", "scene", "--frame-rate", str(args.frame_rate)]
    if area:
        options += ["--start-area", str(area)]
    options += ["--dump-frames", str(folder), "--dump-at", ",".join(map(str, times))]
    env = {"STA_DATA_DIR": str(folder), "STA_DRAW_CENSUS": str(counts), "STA_DRAW_CENSUS_FROM": str(first)}
    counts.unlink(missing_ok=True)
    log = sta_runs.run(args.exe, args.disc, last + 2, options + sta_runs.presses(script),
                       log_path=folder / "run.log", env=env)
    if f"stop: {last + 2} vblanks run" not in log or any(
            not (folder / f"frame_{t:06d}.png").is_file() for t in times):
        raise RuntimeError(f"{name} did not finish its capture")
    row = {"case": name, **read_counts(counts, log)}
    return row


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--exe")
    p.add_argument("--disc")
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--frame-rate", type=int, default=60)
    p.add_argument("--jobs", type=int, default=2)
    p.add_argument("--cases", default="all")
    p.add_argument("--strict", action="store_true")
    args = p.parse_args()
    args.exe = str(Path(args.exe or sta_runs.find_exe()).resolve(strict=True))
    args.disc = sta_runs.find_disc(args.disc)
    args.out = args.out.resolve()
    args.out.mkdir(parents=True, exist_ok=True)
    cases = motion_compare.cases()
    if args.cases != "all":
        cases = {name: cases[name] for name in args.cases.split(",")}
    failed = []
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool, (args.out / "results.csv").open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=["case", *COUNTS, "vu_runs", "run_fallback"])
        writer.writeheader()
        for row in pool.map(lambda item: run_case(args, item), cases.items()):
            writer.writerow(row)
            f.flush()
            active = left_to_ps2(row)
            print(row["case"], row["models"], "batches", *active, flush=True)
            if active or not row["models"]:
                failed.append(row["case"])
    if args.strict and failed:
        sys.exit("Native census failed in " + ", ".join(failed))


if __name__ == "__main__":
    main()
