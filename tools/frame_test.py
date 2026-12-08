#!/usr/bin/env python3
"""The same run every time (Holyland's tools/frame_test.py): the scripted walk played headless with a fixed clock
(--clock) and an empty memory card, --runs times, the pictures at a few vblanks (the title, the menus, the prologue,
the first area, the turn) and every vblank of a stretch of play dumped, and compared byte for byte. Then one more run
dumps the last picture alone, which must be the one the runs that dumped them all wrote: reading pictures back must
leave nothing behind. Every comparison tool (motion_compare.py, ...) stands on this.

    tools/frame_test.py [--disc ISO] [--exe PATH] [--keep DIR] [--frames N,N,...] [--dense A-B] [--runs N]
                        [--renderer scene|native|gs] [-- extra program arguments]
"""
import argparse
import hashlib
import os
import shutil
import sys
import tempfile

import sta_runs

FRAMES = "300,700,1600,2500,3200,4000,5000,5600,6400,7000"
DENSE = "6600-6620"


def dump_run(args, vblanks, folder):
    os.makedirs(folder, exist_ok=True)
    last = max(int(v.split("-")[-1]) for v in vblanks.split(","))
    sta_runs.run(args.exe, args.disc, last + 1,
                 ["--renderer", args.renderer, "--dump-frames", folder, "--dump-at", vblanks] +
                 sta_runs.presses(sta_runs.WALK) + args.extra,
                 log_path=os.path.join(folder, "run.log"))


def digest(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--disc")
    parser.add_argument("--exe")
    parser.add_argument("--frames", default=FRAMES)
    parser.add_argument("--dense", default=DENSE, help="every vblank from A to B too ('none': not)")
    parser.add_argument("--runs", type=int, default=2)
    parser.add_argument("--keep")
    parser.add_argument("--renderer", default="scene", choices=["scene", "native", "gs"])
    parser.add_argument("extra", nargs="*")
    args = parser.parse_args()
    if args.runs < 2:
        sys.exit("frame_test: --runs wants 2 or more")
    args.disc = sta_runs.find_disc(args.disc)
    args.exe = args.exe or sta_runs.find_exe()
    folder = args.keep or tempfile.mkdtemp(prefix="sta_frames_")

    frames = [int(n) for n in args.frames.split(",")]
    dense = []
    if args.dense != "none":
        first, last = (int(n) for n in args.dense.split("-"))
        dense = [n for n in range(first, last + 1) if n not in frames]
    every = sorted(frames + dense)
    names = ["run%d" % i for i in range(args.runs)]
    for name in names:
        dump_run(args, ",".join(str(n) for n in every), os.path.join(folder, name))
    last = max(frames)
    dump_run(args, str(last), os.path.join(folder, "alone"))

    ok = True
    differ = []
    for n in every:
        paths = [os.path.join(folder, name, "frame_%06d.png" % n) for name in names]
        if not all(os.path.exists(p) for p in paths):
            ok = False
            print("vblank %5d: no picture" % n)
            continue
        same = len({digest(p) for p in paths}) == 1
        if n in frames:
            print("vblank %5d: %s%s" % (n, digest(paths[0])[:16], "" if same else "  NOT THE SAME every run"))
        elif not same:
            differ.append(n)
        ok = ok and same
    if dense:
        print("vblanks %s: %s" % (args.dense, "the same every run" if not differ else
                                  "NOT THE SAME every run: " + " ".join(str(n) for n in differ)))
    alone = os.path.join(folder, "alone", "frame_%06d.png" % last)
    together = os.path.join(folder, names[0], "frame_%06d.png" % last)
    alone_same = os.path.exists(alone) and os.path.exists(together) and digest(alone) == digest(together)
    print("vblank %5d alone: %s" % (last, "the same as with the others dumped" if alone_same else
                                    "NOT THE SAME as with the others dumped"))
    ok = ok and alone_same
    if args.keep:
        print("pictures in %s" % folder)
    else:
        shutil.rmtree(folder, ignore_errors=True)
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
