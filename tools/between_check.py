#!/usr/bin/env python3
"""Pictures between judged against their game frames (Holyland's motion_compare judges its pictures between so): at 60
a second every second picture is a picture between, the game's next frame moved half way back to the one before. One
that lies between its neighbours A and B is about as far from each as they are from each other, d(P, A) + d(P, B) ~
d(A, B) (d: the mean difference over the picture); one with something left standing, doubled or garbled is further.
Each case (tools/motion_compare.py's: the walk and the areas) played headless at 60 with every vblank of its stretch
dumped, and each picture rated by (d(P, A) + d(P, B)) / d(A, B) where its neighbours differ enough to say.

    tools/between_check.py --out DIR [--disc ISO] [--exe EXE] [--cases a,b] [--jobs N] [--every N]

Rates near 1 are pictures between where they should be; above 1.5 is worth a look (report.md lists the worst, with
A, P and B side by side).
"""
import argparse
import concurrent.futures
import os
import sys

import numpy as np
from PIL import Image

import motion_compare
import sta_runs

MOVING = 1.0  # (d(A, B) below this: too little motion to say)


def picture(folder, v):
    return np.asarray(Image.open(os.path.join(folder, "frame_%06d.png" % v)).convert("RGB")).astype(np.int16)


def play(args, name, case):
    area, presses, first, last = case
    folder = os.path.join(args.out, name)
    os.makedirs(folder, exist_ok=True)
    # (stretches of 3 consecutive vblanks, one every `every`: few pictures, as the scratch space is small)
    every = args.every * (4 if name == "walk" else 1)
    vblanks = []
    for v in range(first, last - 2, every):
        vblanks += [v, v + 1, v + 2]
    extra = ["--start-area", str(area)] if area is not None else []
    sta_runs.run(args.exe, args.disc, last + 2, ["--frame-rate", "60", "--dump-frames", folder, "--dump-at",
                 ",".join(str(v) for v in vblanks)] + extra + sta_runs.presses(presses),
                 log_path=os.path.join(folder, "log.txt"))
    rated = []
    for v in range(first, last - 2, every):
        a, p, b = picture(folder, v), picture(folder, v + 1), picture(folder, v + 2)
        dab = float(np.abs(a - b).mean())
        if dab < MOVING:
            continue
        rate = (float(np.abs(p - a).mean()) + float(np.abs(p - b).mean())) / dab
        rated.append((rate, v + 1, dab))
    worst = sorted(rated, reverse=True)[:3]
    keep = {w[1] for w in worst} | {w[1] - 1 for w in worst} | {w[1] + 1 for w in worst}
    for file in os.listdir(folder):
        if file.startswith("frame_") and int(file[6:12]) not in keep:
            os.remove(os.path.join(folder, file))
    return name, rated, worst


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", required=True)
    parser.add_argument("--disc")
    parser.add_argument("--exe")
    parser.add_argument("--cases", default="all")
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--every", type=int, default=24, help="a stretch of three vblanks every N (the walk's 4N)")
    args = parser.parse_args()
    cases = motion_compare.cases()
    names = list(cases) if args.cases == "all" else args.cases.split(",")
    args.disc = sta_runs.find_disc(args.disc)
    args.exe = args.exe or sta_runs.find_exe()
    os.makedirs(args.out, exist_ok=True)
    lines = ["# between_check: pictures between against their game frames", "",
             "(d(P, A) + d(P, B)) / d(A, B) for each picture whose neighbours moved; near 1 is between them.", "",
             "| case | rated | median | worst | at |", "|---|---|---|---|---|"]
    worst_all = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for name, rated, worst in pool.map(lambda n: play(args, n, cases[n]), names):
            if not rated:
                lines.append("| %s | 0 | - | - | - |" % name)
                continue
            rates = sorted(r[0] for r in rated)
            lines.append("| %s | %d | %.2f | %.2f | %d |" % (name, len(rated), rates[len(rates) // 2], worst[0][0],
                                                              worst[0][1]))
            worst_all += [(w[0], name, w[1]) for w in worst]
            print(lines[-1], flush=True)
    lines += ["", "## The worst", ""]
    for rate, name, v in sorted(worst_all, reverse=True)[:8]:
        folder = os.path.join(args.out, name)
        sheet = np.concatenate([picture(folder, v - 1), picture(folder, v), picture(folder, v + 1)], axis=1)
        path = os.path.join(args.out, "%s_%06d.png" % (name, v))
        Image.fromarray(sheet.astype(np.uint8)).save(path)
        lines.append("- %s vblank %d: %.2f (A, P, B: %s)" % (name, v, rate, os.path.basename(path)))
    with open(os.path.join(args.out, "report.md"), "w") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines[lines.index("## The worst"):]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
