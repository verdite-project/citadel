#!/usr/bin/env python3
"""Save states checked end to end (docs/SAVE_STATES.md): the scripted walk into the first area is run twice, once
saving a state at vblank SAVE_AT and once loading that state before the game starts. The pictures dumped after
SAVE_AT (the state is taken after SAVE_AT's own picture) must be the same byte for byte in both runs: with
paraLLEl-GS (--renderer gs). The scene renderer keeps depth as floats on the GPU, which a state (the GS's memory)
holds as whole numbers: after a load a few pixels where depths tie may come out a level or two apart (as Holyland's
own renderer); --near N passes pictures whose every channel is within N of the saving run's, and prints how far
each differing picture is.

    tools/state_test.py --disc ISO [--build out/linux-clang] [--renderer gs|scene] [--save-at 5000]
                        [--until 6000] [--every 50] [--work out/state_test] [--near N]

The work folder (made afresh) holds the data folder, the memory card, both runs' pictures and their logs (saved.log,
loaded.log; sanitizer reports are printed too); it is removed when
every picture matches, unless --keep."""
import argparse
import filecmp
import os
import shutil
import subprocess
import sys

# the walk into the first area (docs/plans/holyland-features-loop.md)
WALK = ["600:circle", "1500:start", "1800:circle", "2400:circle", "3000:circle", "3300:cross", "3600:cross",
        "4300:start", "5400:lup:700", "6200:rleft:240", "6600:lup:1500"]


def run(args, work, extra, dump):
    env = dict(os.environ, STA_DATA_DIR=os.path.join(work, "data"))
    command = [os.path.join(args.build, "citadel"), "--disc", args.disc, "--saves", os.path.join(work, "saves"),
               "--headless", "--fast", "--renderer", args.renderer, "--frames", str(args.until + 1),
               "--dump-frames", dump, "--dump-at", ",".join(str(v) for v in vblanks(args))] + extra
    for press in WALK:
        command += ["--press", press]
    os.makedirs(dump, exist_ok=True)
    result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=args.timeout)
    with open(dump + ".log", "w") as log:
        log.write(result.stderr)
    lines = [line for line in result.stderr.splitlines()
             if "state:" in line or "fatal" in line or "runtime error" in line or "AddressSanitizer" in line]
    for line in lines:
        print("  " + line)
    return result.returncode


def distance(a, b):
    """(pixels that differ, the largest channel difference) between two pictures; None when their sizes differ"""
    from PIL import Image, ImageChops

    first, second = Image.open(a).convert("RGBA"), Image.open(b).convert("RGBA")
    if first.size != second.size:
        return None
    r, g, b, alpha = ImageChops.difference(first, second).split()
    most = ImageChops.lighter(ImageChops.lighter(r, g), ImageChops.lighter(b, alpha))
    return most.width * most.height - most.histogram()[0], most.getextrema()[1]


def vblanks(args):
    return range(args.save_at + args.every, args.until + 1, args.every)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--disc", required=True)
    parser.add_argument("--build", default="out/linux-clang")
    parser.add_argument("--renderer", default="scene")
    parser.add_argument("--save-at", type=int, default=5000)
    parser.add_argument("--until", type=int, default=6000)
    parser.add_argument("--every", type=int, default=50)
    parser.add_argument("--work", default="out/state_test")
    parser.add_argument("--timeout", type=int, default=900)
    parser.add_argument("--keep", action="store_true")
    parser.add_argument("--near", type=int, default=0)
    args = parser.parse_args()

    work = os.path.abspath(args.work)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    print(f"saving at {args.save_at} ({args.renderer})")
    if run(args, work, ["--state-save-at", str(args.save_at)], os.path.join(work, "saved")) != 0:
        print("FAIL: the saving run did not end well")
        return 1
    print("loading")
    if run(args, work, ["--state-load", "0"], os.path.join(work, "loaded")) != 0:
        print("FAIL: the loading run did not end well")
        return 1
    differ, far = [], []
    for v in vblanks(args):
        name = f"frame_{v:06d}.png"
        a, b = os.path.join(work, "saved", name), os.path.join(work, "loaded", name)
        if not os.path.exists(a) or not os.path.exists(b):
            differ.append(v)
            far.append(v)
            print(f"  {v}: missing")
        elif not filecmp.cmp(a, b, shallow=False):
            differ.append(v)
            near = distance(a, b)
            if near is None or near[1] > args.near:
                far.append(v)
            print(f"  {v}: " + ("another size" if near is None else f"{near[0]} pixels differ, by {near[1]} at most"))
    total = len(vblanks(args))
    print(f"{total - len(differ)} of {total} pictures the same" + (f"; differ at {differ}" if differ else ""))
    if differ and not far:
        print(f"all within {args.near} of the saving run's")
    if not far and not args.keep:
        shutil.rmtree(work)
    return 1 if far else 0


if __name__ == "__main__":
    sys.exit(main())
