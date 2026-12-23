#!/usr/bin/env python3
"""The draw census (port/include/port/draw_census.h, docs/plans/native-renderer.md slice 1) over the scripted walk and
every area a new game can begin in: what each game frame hands the renderer, and from where. One table, a column a
run, each count's mean a game frame (and the most in one frame, for the walk).

    tools/draw_census.py [--draw native|ps2] [--disc ISO] [--exe EXE] [--areas 10,12] [--jobs N] [--frames N] [--out FILE]
"""
import argparse
import concurrent.futures
import os
import tempfile

import sta_runs

IN_AREA_FROM = sta_runs.IN_AREA + 200  # the vblank the area's play is counted from
WALK_FROM = 5500


def census(args, name, presses, frames, from_vblank, extra):
    with tempfile.TemporaryDirectory(prefix="sta_census_") as tmp:
        out = os.path.join(tmp, "census.tsv")
        sta_runs.run(args.exe, args.disc, frames, ["--renderer", "scene", "--draw", args.draw] +
                     sta_runs.presses(presses) + extra,
                     env={"STA_DATA_DIR": tmp, "STA_DRAW_CENSUS": out, "STA_DRAW_CENSUS_FROM": str(from_vblank)})
        rows = {}
        with open(out) as f:
            for line in f:
                if line.startswith("#"):
                    continue
                key, total, mean, most = line.rstrip("\n").split("\t")
                rows[key] = (float(mean), int(most))
        return name, rows


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--disc")
    parser.add_argument("--exe")
    parser.add_argument("--draw", choices=["ps2", "native"], default="ps2")
    parser.add_argument("--areas", help="map files, comma-separated (default: all of sta_runs.AREAS)")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--frames", type=int, default=600, help="vblanks of play in each area (default 600)")
    parser.add_argument("--out", help="also write the table here")
    args = parser.parse_args()
    args.exe = os.path.abspath(args.exe or sta_runs.find_exe())
    args.disc = sta_runs.find_disc(args.disc)
    areas = [int(a) for a in args.areas.split(",")] if args.areas else sta_runs.AREAS

    jobs = [("walk", sta_runs.WALK, 10000, WALK_FROM, [])]
    start = sta_runs.IN_AREA
    for area in areas:
        presses = sta_runs.NEW_GAME + ["%d:lleft:90" % (start + 20), "%d:lup:150" % (start + 130)]
        jobs.append(("a%d" % area, presses, start + 200 + args.frames, IN_AREA_FROM, ["--start-area", str(area)]))
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        results = dict(pool.map(lambda j: census(args, *j), jobs))

    names = [j[0] for j in jobs]
    keys = list(results["walk"].keys())
    lines = ["count\twalk most\t" + "\t".join(names)]
    for key in keys:
        cells = ["%.0f" % results[n][key][0] if key in results[n] else "-" for n in names]
        lines.append("%s\t%d\t%s" % (key, results["walk"][key][1], "\t".join(cells)))
    text = "\n".join(lines) + "\n"
    print(text, end="")
    if args.out:
        with open(args.out, "w") as f:
            f.write(text)


if __name__ == "__main__":
    main()
