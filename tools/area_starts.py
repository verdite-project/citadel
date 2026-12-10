#!/usr/bin/env python3
"""Every map file a new game can begin in (tools/sta_runs.py AREAS) started and played a little, headless with no
renderer: each run must end by itself. A crash in an area's own creatures or objects shows here, before anything
looks at pictures (map files 53 and 71 crashed so until 2026-12-09: a creature's light texture hashed its lights
from an EE address read as a pointer).

    tools/area_starts.py [--disc ISO] [--exe EXE] [--areas 53,71] [--jobs N] [--frames N] [-- extra program arguments]
"""
import argparse
import concurrent.futures
import os
import shutil
import subprocess
import sys
import tempfile

import sta_runs


def play(args, area):
    """(area, exit code, the output's end)"""
    saves = tempfile.mkdtemp(prefix="sta_saves_")
    start = sta_runs.IN_AREA
    presses = sta_runs.NEW_GAME + ["%d:lleft:90" % (start + 20), "%d:lup:150" % (start + 130),
                                   "%d:r1" % (start + 300)]
    cmd = [args.exe, "--disc", args.disc, "--frames", str(start + args.frames), "--clock", sta_runs.CLOCK,
           "--saves", saves, "--headless", "--fast", "--renderer", "none", "--start-area", str(area)]
    cmd += sta_runs.presses(presses) + args.extra
    try:
        result = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    finally:
        shutil.rmtree(saves, ignore_errors=True)
    return area, result.returncode, result.stdout[-3000:]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--disc")
    parser.add_argument("--exe")
    parser.add_argument("--areas", help="map files, comma-separated (default: all of sta_runs.AREAS)")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    parser.add_argument("--frames", type=int, default=600, help="vblanks played in the area (600)")
    parser.add_argument("extra", nargs="*", help="after --: more program arguments")
    args = parser.parse_args()
    args.exe = os.path.abspath(args.exe or sta_runs.find_exe())
    args.disc = sta_runs.find_disc(args.disc)
    areas = [int(a) for a in args.areas.split(",")] if args.areas else sta_runs.AREAS

    failed = []
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        for area, code, tail in pool.map(lambda a: play(args, a), areas):
            if code != 0:
                failed.append(area)
                sys.stdout.write(tail)
                print("map file %d: the program exited with 0x%08x" % (area, code & 0xFFFFFFFF))
    print("%d of %d map files started and played" % (len(areas) - len(failed), len(areas)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
