#!/usr/bin/env python3
"""The scene renderer against paraLLEl-GS in motion (Holyland's tools/motion_compare.py, cut to what Citadel can play):
each case played once with --compare-renderers, so both renderers draw the same game, and their pictures compared at
every vblank of the case's stretch. Ranks the worst pictures and writes, for each, the scene renderer's picture,
paraLLEl-GS's and the scene's with the pixels off by more than 8 marked red, side by side.

    tools/motion_compare.py --out DIR [--disc ISO] [--exe EXE] [--cases a,b|list] [--jobs N] [--top N]
                            [--every N] [-- extra program arguments, e.g. --scale 3]

At --scale 2 or 3 the scene renderer's picture is averaged down to the GS's size before it is compared.

Cases: `walk` (the title, the menus and the prologue, then into the first area, the turn), and `area_N` for each map
file a new game can begin in (tools/sta_runs.py AREAS): the area's start, a turn left, a walk forward, an attack;
and `menu_N`, the pause menu over areas 10 and 61: opened, into its screens and back.
Only field 1's pictures (odd vblanks) are compared: on field 0 paraLLEl-GS mixes the field before into the odd lines while the view
moves (docs/OVERNIGHT.md), which shows as a difference of its own. Only each case's worst pictures are kept.

Pictures, logs and the report (report.md) go into --out: they hold the game's pictures, keep them out of the
repository. With the fixed clock every run is the same (tools/frame_test.py), so a case run again after a fix is
compared with the same game.
"""
import argparse
import concurrent.futures
import os
import re
import sys

import numpy as np
from PIL import Image

import sta_runs

COMPARE = re.compile(r"compare (\d+) \(field (\d)\): (\d+)x(\d+), ([\d.]+)% of pixels off by more than 8, "
                     r"mean difference ([\d.]+)")


def cases():
    """name -> (--start-area or None, presses, first vblank, last vblank)"""
    out = {"walk": (None, sta_runs.WALK, 500, 7600)}
    start = sta_runs.IN_AREA
    for area in sta_runs.AREAS:
        presses = sta_runs.NEW_GAME + ["%d:rleft:90" % (start + 20), "%d:lup:150" % (start + 130),
                                       "%d:rright:60" % (start + 300), "%d:lright" % (start + 380)]
        out["area_%d" % area] = (area, presses, start, start + 520)
    # the pause menu over a live area: opened, into its screens and back, down its list (the 2D over the 3D)
    for area in (10, 61):
        presses = sta_runs.NEW_GAME + ["%d:start" % (start + 100), "%d:circle" % (start + 200),
                                       "%d:down" % (start + 300), "%d:down" % (start + 350), "%d:circle" % (start + 400),
                                       "%d:cross" % (start + 500), "%d:cross" % (start + 550), "%d:down" % (start + 600),
                                       "%d:circle" % (start + 650), "%d:cross" % (start + 750), "%d:start" % (start + 850)]
        out["menu_%d" % area] = (area, presses, start, start + 900)
    return out


def play(args, name, case):
    area, presses, first, last = case
    folder = os.path.join(args.out, name)
    os.makedirs(folder, exist_ok=True)
    # (odd vblanks: field 1, which the game's interlaced display gives every second vblank; the step kept even)
    step = 2 * args.every * (4 if name == "walk" else 1)
    vblanks = ",".join(str(v) for v in range(first | 1, last + 1, step))
    extra = ["--start-area", str(area)] if area is not None else []
    out = sta_runs.run(args.exe, args.disc, last + 2,
                       ["--compare-renderers", "--draw", "ps2", "--dump-frames", folder, "--dump-at", vblanks] + extra +
                       sta_runs.presses(presses) + args.extra,
                       log_path=os.path.join(folder, "log.txt"))
    found = []
    for m in COMPARE.finditer(out):
        found.append({"case": name, "vblank": int(m.group(1)), "field": int(m.group(2)),
                      "off": float(m.group(5)), "mean": float(m.group(6))})
    keep_worst(folder, found, KEPT_A_CASE)
    return name, found


KEPT_A_CASE = 3  # (the worst pictures kept a case: a pair is 3 MB, and the scratch space is small)


def keep_worst(folder, found, top):
    """Only the case's `top` worst field-1 pictures kept (a pair is about 3 MB)"""
    keep = {r["vblank"] for r in sorted((r for r in found if r["field"] == 1), key=lambda r: -r["off"])[:top]}
    for file in os.listdir(folder):
        m = re.match(r"frame_(\d+)_(scene|gs)\.png$", file)
        if m and int(m.group(1)) not in keep:
            os.remove(os.path.join(folder, file))


def marked(case_dir, vblank, out_path):
    """scene | paraLLEl-GS | scene with the pixels off by more than 8 in red"""
    gs = Image.open(os.path.join(case_dir, "frame_%06d_gs.png" % vblank)).convert("RGB")
    scene = Image.open(os.path.join(case_dir, "frame_%06d_scene.png" % vblank)).convert("RGB")
    if scene.size != gs.size:  # (--scale 2 or 3: averaged down, as the program compared it)
        scene = scene.resize(gs.size, Image.BOX)
    a = np.asarray(scene).astype(int)
    b = np.asarray(gs).astype(int)
    off = np.abs(a - b).max(axis=2) > 8
    m = a.copy()
    m[off] = [255, 0, 0]
    sheet = np.concatenate([a, b, m], axis=1).astype(np.uint8)
    Image.fromarray(sheet).save(out_path)
    ys, xs = np.nonzero(off)
    if len(xs) == 0:
        return "none"
    return "x %d-%d, y %d-%d" % (xs.min(), xs.max(), ys.min(), ys.max())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", required=True)
    parser.add_argument("--disc")
    parser.add_argument("--exe")
    parser.add_argument("--cases", default="all")
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--top", type=int, default=12)
    parser.add_argument("--every", type=int, default=1,
                        help="a field-1 picture every 2N vblanks (the walk's every 8N)")
    parser.add_argument("extra", nargs="*")
    args = parser.parse_args()
    every_case = cases()
    if args.cases == "list":
        print("\n".join(every_case))
        return 0
    names = list(every_case) if args.cases == "all" else args.cases.split(",")
    for n in names:
        if n not in every_case:
            sys.exit("motion_compare: no case %s (--cases list)" % n)
    args.disc = sta_runs.find_disc(args.disc)
    args.exe = args.exe or sta_runs.find_exe()
    os.makedirs(args.out, exist_ok=True)

    results = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for name, found in pool.map(lambda n: play(args, n, every_case[n]), names):
            results += found
            one = [r for r in found if r["field"] == 1]
            worst = max(one, key=lambda r: r["off"]) if one else None
            print("%-9s %4d pictures, field 1 worst %s" % (
                name, len(found), "%.2f%% at %d" % (worst["off"], worst["vblank"]) if worst else "-"), flush=True)

    ranked = sorted((r for r in results if r["field"] == 1), key=lambda r: -r["off"])
    lines = ["# motion_compare: the scene renderer against paraLLEl-GS", "",
             "Pixels off by more than 8 in a channel, field 1 only (field 0: paraLLEl-GS's field mixing).", "",
             "| case | pictures | median % | worst % | at |", "|---|---|---|---|---|"]
    for name in names:
        one = sorted(r["off"] for r in results if r["case"] == name and r["field"] == 1)
        if not one:
            lines.append("| %s | 0 | - | - | - |" % name)
            continue
        worst = max((r for r in results if r["case"] == name and r["field"] == 1), key=lambda r: r["off"])
        lines.append("| %s | %d | %.2f | %.2f | %d |" % (name, len(one), one[len(one) // 2], worst["off"],
                                                          worst["vblank"]))
    lines += ["", "## The worst %d" % args.top, ""]
    marks = os.path.join(args.out, "worst")
    os.makedirs(marks, exist_ok=True)
    for r in ranked[:args.top]:
        path = os.path.join(marks, "%s_%06d.png" % (r["case"], r["vblank"]))
        case_dir = os.path.join(args.out, r["case"])
        if not os.path.exists(os.path.join(case_dir, "frame_%06d_scene.png" % r["vblank"])):
            lines.append("- %s vblank %d: %.2f%% off, mean %.2f (not kept)" % (r["case"], r["vblank"], r["off"],
                                                                             r["mean"]))
            continue
        where = marked(case_dir, r["vblank"], path)
        lines.append("- %s vblank %d: %.2f%% off, mean %.2f; off pixels at %s: worst/%s" % (
            r["case"], r["vblank"], r["off"], r["mean"], where, os.path.basename(path)))
    with open(os.path.join(args.out, "report.md"), "w") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines[4:]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
