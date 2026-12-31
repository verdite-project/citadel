#!/usr/bin/env python3
"""The menus between the game's frames: every piece on its way from its own place in the frame before.

    tools/menu_motion_test.py --out DIR [--disc ISO] [--exe EXE] [--cases NAME,...|list] [--jobs N] [--keep]

Each case is played twice, at 30 pictures a second and at 60. At 60 the first picture of each game frame is the very
start of the way, so it must be the frame before: what the run at 30 shows at that moment. A plate that went to another
row, a letter away from its word, or a panel ahead of its text is pixels that differ. Pieces the frame before did not
have, at the screen's edge or fading in, are what may. Each case's worst pictures are kept: 30, 60, and 60 with the
pixels off in red.
"""
import argparse
import concurrent.futures
from pathlib import Path
import shutil
import sys

import numpy as np
from PIL import Image

import sta_runs

OFF_LEVELS = 8     # a pixel is off when a colour is by more than this
# % of a picture's pixels off at most. Rows on the wrong plates made 20 on the save wheel, the arcs left behind 12.
MOST_OFF = 6.0       # a menu's first frame, whole panels fading in
MOST_OFF_LIST = 2.5  # a list turning, where a row comes in or, at the wheel's end, all leave at once
# ... and in as many of a case's pictures as the game changes at once: its background dimmed, a map's picture swapped, a list gone
MOST_OFF_CHANGED = 9.0
KEPT = 3
IN_AREA = ["--start-area", "10"]


def taps(first, every, buttons):
    return [f"{first + i * every}:{b}" for i, b in enumerate(buttons.split())]


def event(menu, *presses):
    """In an area, one of the game's menus asked for at vblank 5000"""
    return IN_AREA + ["--event", f"5000:{menu}"], sta_runs.NEW_GAME + [p for some in presses for p in some]


SAVED = ["5150:circle", "5250:circle", "5400:circle", "5600:circle"]  # into the card's slots, slot 1 saved
MAPS = ["5150:down", "5200:down", "5250:circle", "5400:circle"]       # the databook's list of maps

# name -> ((arguments, presses), first vblank, last, most off, pictures changed at once). Quick presses turn a list by several rows at once.
CASES = {
    "title": (([], sta_runs.WALK), 1490, 1860, MOST_OFF, 1),
    "options": (([], sta_runs.WALK[:4] + taps(2600, 40, "down down up up down")), 2590, 2790, MOST_OFF_LIST, 0),
    "option_page": (([], sta_runs.WALK[:4] + ["2600:down", "2650:circle", "2800:cross"]), 2640, 2860, MOST_OFF, 0),
    "save_wheel": (event(10, SAVED, taps(5700, 60, "down up down down up up")), 5690, 6060, MOST_OFF_LIST, 0),
    "save_wheel_quick": (event(10, SAVED, taps(5700, 8, "down down down down up up up up"),
                               taps(5820, 60, "up down")), 5690, 5960, MOST_OFF_LIST, 0),
    "status": (event(20, taps(5150, 40, "down down up up"), ["5320:circle", "5420:cross"]), 5000, 5480, MOST_OFF, 1),
    "databook": (event(20, MAPS, taps(5500, 40, "down down up up")), 5490, 5660, MOST_OFF_LIST, 1),
    "databook_quick": (event(20, MAPS, taps(5500, 8, "down down down down up up up up")), 5490, 5640, MOST_OFF_LIST, 1),
    "shop": (event(31, taps(5150, 40, "down up"), ["5250:circle", "5450:cross"]), 5000, 5520, MOST_OFF, 1),
}


def play(args, name, rate):
    (options, presses), first, last, *_ = CASES[name]
    folder = args.out / f"{name}_{rate}"
    folder.mkdir()
    dumps = ["--dump-frames", str(folder), "--dump-at", ",".join(map(str, range(first, last + 1)))]
    sta_runs.run(args.exe, args.disc, last + 2, ["--frame-rate", str(rate), *dumps, *options, *sta_runs.presses(presses)],
                 log_path=folder / "log.txt", env={"STA_DATA_DIR": str(folder / "data")})


def picture(args, name, rate, vblank):
    with Image.open(args.out / f"{name}_{rate}" / f"frame_{vblank:06d}.png") as image:
        return np.asarray(image.convert("RGB"), dtype=np.int16)


def off(a, b):
    return np.abs(a - b).max(axis=2) > OFF_LEVELS


def compare(args, name):
    """The case's pictures at the start of the way: (% off, vblank), the worst first"""
    _, first, last, *_ = CASES[name]
    # The game's frames come every second vblank. Which ones: where the run at 30 changes.
    changes = [0, 0]
    before = picture(args, name, 30, first)
    for v in range(first + 1, last + 1):
        now = picture(args, name, 30, v)
        changes[v % 2] += int(off(before, now).sum())
        before = now
    start = first + (first % 2 != changes.index(max(changes)))
    if min(changes) > 0.1 * max(changes):
        raise ValueError(f"{name}: the game's frames are not at every second vblank ({changes})")
    found = [(float(off(picture(args, name, 30, v), picture(args, name, 60, v)).mean() * 100), v)
             for v in range(start, last + 1, 2)]
    return sorted(found, reverse=True)


def sheet(args, name, vblank):
    a, b = picture(args, name, 30, vblank), picture(args, name, 60, vblank)
    marked = b.copy()
    marked[off(a, b)] = (255, 0, 0)
    Image.fromarray(np.concatenate((a, b, marked), axis=1).astype(np.uint8)).save(args.out / f"{name}_{vblank}.png")


def check(args, name):
    found = compare(args, name)
    for _, vblank in found[:KEPT]:
        sheet(args, name, vblank)
    if not args.keep:
        for rate in (30, 60):
            shutil.rmtree(args.out / f"{name}_{rate}")
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--disc")
    parser.add_argument("--exe")
    parser.add_argument("--cases", default=",".join(CASES))
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--keep", action="store_true", help="every picture kept")
    args = parser.parse_args()
    if args.cases == "list":
        print("\n".join(CASES))
        return 0
    names = args.cases.split(",")
    unknown = [n for n in names if n not in CASES]
    if unknown or args.out is None:
        parser.error(f"no case {unknown[0]}" if unknown else "--out is required")
    args.exe = args.exe or sta_runs.find_exe()
    args.disc = sta_runs.find_disc(args.disc)
    args.out.mkdir(parents=True, exist_ok=True)
    passed, pictures = True, 0
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        list(pool.map(lambda job: play(args, *job), [(n, rate) for n in names for rate in (30, 60)]))
        for name, found in zip(names, pool.map(lambda n: check(args, n), names)):
            *_, most, changed = CASES[name]
            good = found[0][0] <= (MOST_OFF_CHANGED if changed else most) and found[changed][0] <= most
            passed, pictures = passed and good, pictures + len(found)
            worst = ", ".join(f"{share:.2f}% at {vblank}" for share, vblank in found[:KEPT])
            print(f"{'pass' if good else 'FAIL'}  {name:17} {len(found)} pictures, off on average "
                  f"{sum(f[0] for f in found) / len(found):.3f}%, most {worst} (allowed {most}%, {changed} changed at once)")
    print(f"{pictures} pictures")
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
