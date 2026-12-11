#!/usr/bin/env python3
"""How the scene renderer keeps time in a real window (Holyland's tools/pace_test.py, cut to what Citadel has: no
teleport, no simulated presenter): the scripted walk, or a new game begun in an area, played in a window at each
--rates, and the renderer's own counts read from its log at the end: the pictures taken for the window and how late
after their times (median, 90th percentile, the most, how many more than half a vblank), the pictures between offered
and made, those left out, and the vblanks shown again with no GPU work.

    tools/pace_test.py [--disc ISO] [--exe PATH] [--rates 60,120,240] [--area N] [--frames N] [-- extra args]

Needs a display (it opens the game's window). Run one at a time, with the GPU otherwise idle.
"""
import argparse
import re
import sys

import sta_runs

TAKEN = re.compile(r"(\d+) pictures taken for the window, late after their times by ([\d.]+) ms \(median\), ([\d.]+) "
                   r"\(90th percentile\), ([\d.]+) at most; (\d+) more than half a vblank late")
PULLED = re.compile(r"pictures between by pull: (\d+) offered, (\d+) made; left out: (\d+) passed, (\d+) for a nearer "
                    r"moment, (\d+) with none to make \(a cut, no frame\), (\d+) with no room")
AGAIN = re.compile(r"(\d+) vblanks' pictures shown again")


def pace(args, rate):
    presses = sta_runs.WALK
    extra = []
    if args.area is not None:
        start = sta_runs.IN_AREA
        presses = sta_runs.NEW_GAME + ["%d:rleft:200" % (start + 20), "%d:lup:600" % (start + 300),
                                       "%d:rright:300" % (start + 1000), "%d:lright" % (start + 1400)]
        extra = ["--start-area", str(args.area)]
    out = sta_runs.run(args.exe, args.disc, args.frames, ["--frame-rate", str(rate)] + extra +
                       sta_runs.presses(presses) + args.extra, headless=False, fast=False)
    result = {"rate": rate}
    m = TAKEN.search(out)
    if m:
        result.update(taken=int(m.group(1)), median_ms=float(m.group(2)), p90_ms=float(m.group(3)),
                      most_ms=float(m.group(4)), half_late=int(m.group(5)))
    m = PULLED.search(out)
    if m:
        result.update(offered=int(m.group(1)), made=int(m.group(2)), passed=int(m.group(3)), nearer=int(m.group(4)),
                      none=int(m.group(5)), no_room=int(m.group(6)))
    m = AGAIN.search(out)
    if m:
        result["again"] = int(m.group(1))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--disc")
    parser.add_argument("--exe")
    parser.add_argument("--rates", default="60,120,240")
    parser.add_argument("--area", type=int, help="a new game begun in this map file (tools/sta_runs.py AREAS)")
    parser.add_argument("--frames", type=int, default=8000)
    parser.add_argument("extra", nargs="*")
    args = parser.parse_args()
    args.disc = sta_runs.find_disc(args.disc)
    args.exe = args.exe or sta_runs.find_exe()
    ok = True
    for rate in (int(r) for r in args.rates.split(",")):
        r = pace(args, rate)
        if "taken" not in r:
            print("%d a second: no pictures taken for the window (no display?)" % rate)
            ok = False
            continue
        line = ("%3d a second: %d pictures shown, late by %.2f ms (median), %.2f (90th), %.2f at most, %d more than "
                "half a vblank late" % (rate, r["taken"], r["median_ms"], r["p90_ms"], r["most_ms"], r["half_late"]))
        if "offered" in r:
            line += "; between: %d offered, %d made, %d passed, %d nearer, %d none, %d no room" % (
                r["offered"], r["made"], r["passed"], r["nearer"], r["none"], r["no_room"])
        if "again" in r:
            line += "; %d shown again" % r["again"]
        print(line, flush=True)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
