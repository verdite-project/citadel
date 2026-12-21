#!/usr/bin/env python3
"""Save states checked end to end (docs/SAVE_STATES.md): the scripted walk into the first area is run twice, once
saving a state at vblank SAVE_AT and once loading that state before the game starts. The pictures dumped after
SAVE_AT (the state is taken after SAVE_AT's own picture) must be the same byte for byte in both runs: with
paraLLEl-GS (--renderer gs). The scene renderer keeps depth as floats on the GPU, which a state (the GS's memory)
holds as whole numbers: after a load a few pixels where depths tie may come out a level or two apart (as Holyland's
own renderer); --near N passes pictures whose every channel is within N of the saving run's, and prints how far
each differing picture is.

    tools/state_test.py --disc ISO [--exe EXE | --build DIR] [--renderer gs|scene] [--draw native|ps2] [--save-at 5000]
                        [--until 6000] [--every 50] [--work out/state_test] [--near N]
                        [--area N] [--frame-rate N] [--check-pending]

--check-pending compares the first 14 pictures delivered after loading in the native scene renderer
and checks its draw census for a one-frame fallback. Try both odd and even save vblanks.

A new run folder under --work holds the data folder, the memory card, both runs' pictures, and their logs (saved.log,
loaded.log). It is removed when every picture passes, unless --keep."""
import argparse
import filecmp
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile

import sta_runs


def executable(args):
    if args.exe:
        return Path(args.exe).resolve(strict=True)
    if args.build:
        names = ("citadel.exe", "citadel") if os.name == "nt" else ("citadel", "citadel.exe")
        for name in names:
            path = Path(args.build) / name
            if path.is_file():
                return path.resolve()
        raise FileNotFoundError(f"no citadel executable under {args.build}")
    return Path(sta_runs.find_exe()).resolve(strict=True)


def run(args, work, extra, dump, expected):
    env = dict(os.environ, STA_DATA_DIR=str(work / "data"))
    times = vblanks(args)
    if args.check_pending:
        # Prime the readback ring, including when the saved vblank repeated a picture.
        times = [args.save_at - 2, args.save_at, args.save_at + 1, args.save_at + 2] + times
        env["STA_DRAW_CENSUS"] = str(dump.with_suffix(".tsv"))
        env["STA_DRAW_CENSUS_FROM"] = str(args.save_at)
    command = [str(args.exe), "--disc", str(args.disc), "--saves", str(work / "saves"), "--clock", sta_runs.CLOCK,
               "--headless", "--fast", "--renderer", args.renderer, "--frames", str(args.until + 1),
               "--dump-frames", str(dump), "--dump-at", ",".join(str(v) for v in times)]
    if args.area is not None:
        command += ["--start-area", str(args.area)]
    if args.frame_rate is not None:
        command += ["--frame-rate", str(args.frame_rate)]
    if args.draw is not None:
        command += ["--draw", args.draw]
    command += extra + sta_runs.presses(sta_runs.WALK if args.area is None else sta_runs.NEW_GAME)
    dump.mkdir()
    log = dump.with_suffix(".log")
    command_text = subprocess.list2cmdline(command) if os.name == "nt" else shlex.join(command)
    with log.open("w", encoding="utf-8") as stream:
        stream.write(command_text + "\n")
        stream.flush()
        try:
            result = subprocess.run(command, cwd=work, env=env, stdout=stream, stderr=subprocess.STDOUT,
                                    timeout=args.timeout)
        except subprocess.TimeoutExpired:
            print(f"  timed out after {args.timeout} seconds (see {log})")
            return 1
    lines = [line for line in log.read_text(encoding="utf-8", errors="replace").splitlines()
             if "state:" in line or "fatal" in line or "runtime error" in line or "AddressSanitizer" in line]
    for line in lines:
        print("  " + line)
    if result.returncode == 0 and not any(expected in line for line in lines):
        print(f"  expected {expected!r} (see {log})")
        return 1
    if result.returncode == 0 and args.check_pending:
        with dump.with_suffix(".tsv").open(encoding="utf-8") as stream:
            rows = (line.split("\t") for line in stream if not line.startswith("#"))
            counts = {row[0]: int(row[1]) for row in rows}
        gates = ["model batches falling back to VU1", "shadow volumes falling back to VU1",
                 "billboards falling back to VU1", "2D packet fallback batches", "GIF primitives received by scene",
                 "model batches needing GS texture", "model and particle materials needing GS state",
                 "world draws using compatibility materials", "UI material mismatches"]
        failures = {key: counts[key] for key in gates if counts[key]}
        if failures or not counts["model batches drawn from records"]:
            print(f"  expected a native game frame without packet fallback, got {failures}")
            return 1
    return result.returncode


def distance(a, b):
    """(pixels that differ, the largest channel difference) between two pictures; None when their sizes differ"""
    from PIL import Image, ImageChops

    with Image.open(a) as first_file, Image.open(b) as second_file:
        first, second = first_file.convert("RGBA"), second_file.convert("RGBA")
    if first.size != second.size:
        return None
    r, g, b, alpha = ImageChops.difference(first, second).split()
    most = ImageChops.lighter(ImageChops.lighter(r, g), ImageChops.lighter(b, alpha))
    return most.width * most.height - most.histogram()[0], most.getextrema()[1]


def vblanks(args):
    times = range(args.save_at + args.every, args.until + 1, args.every)
    if not args.check_pending:
        return times
    # Scene pictures reach the headless caller two vblanks after recording.
    return sorted(set(range(args.save_at + 3, args.save_at + 17)).union(
        v for v in times if v >= args.save_at + 3))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--disc", required=True)
    binaries = parser.add_mutually_exclusive_group()
    binaries.add_argument("--build")
    binaries.add_argument("--exe")
    parser.add_argument("--renderer", choices=("scene", "gs"), default="scene")
    parser.add_argument("--draw", choices=("native", "ps2"), help="scene renderer's draw path")
    parser.add_argument("--save-at", type=int, default=5000)
    parser.add_argument("--until", type=int, default=6000)
    parser.add_argument("--every", type=int, default=50)
    parser.add_argument("--area", type=int, choices=sta_runs.AREAS)
    parser.add_argument("--frame-rate", type=int)
    parser.add_argument("--check-pending", action="store_true")
    parser.add_argument("--work", default="out/state_test")
    parser.add_argument("--timeout", type=int, default=900)
    parser.add_argument("--keep", action="store_true")
    parser.add_argument("--near", type=int, default=0)
    args = parser.parse_args()

    if args.save_at < 1 or args.every < 1 or args.until < args.save_at + args.every:
        parser.error("choose positive --save-at and --every, and an --until with at least one comparison")
    if args.timeout < 1 or not 0 <= args.near <= 255:
        parser.error("--timeout must be positive and --near must be in 0..255")
    if args.draw is not None and args.renderer != "scene":
        parser.error("--draw requires --renderer scene")
    if args.check_pending and (args.draw != "native" or args.save_at < 3 or args.until < args.save_at + 16):
        parser.error("--check-pending requires native draws and at least 16 vblanks after saving")
    args.exe = executable(args)
    args.disc = Path(args.disc).resolve(strict=True)
    root = Path(args.work)
    root.mkdir(parents=True, exist_ok=True)
    # Resolve an existing directory. A missing intermediate component can
    # produce a Windows extended-length prefix incompatible with SDK paths.
    root = root.resolve(strict=True)
    work = Path(tempfile.mkdtemp(prefix="run-", dir=root))
    print(f"capturing in {work}")
    render = f"{args.renderer}, draw {args.draw}" if args.draw is not None else args.renderer
    print(f"saving at {args.save_at} ({render})", flush=True)
    if run(args, work, ["--state-save-at", str(args.save_at)], work / "saved",
           f"state: saved to slot 0 at vblank {args.save_at} (") != 0:
        print("FAIL: the saving run did not end well")
        return 1
    if not (work / "data" / "states" / "slot0.stastate").is_file():
        print("FAIL: the saving run did not write slot 0")
        return 1
    print("loading", flush=True)
    if run(args, work, ["--state-load", "0"], work / "loaded",
           f"state: loaded slot 0, saved at vblank {args.save_at} (") != 0:
        print("FAIL: the loading run did not end well")
        return 1
    differ, far = [], []
    for v in vblanks(args):
        name = f"frame_{v:06d}.png"
        a, b = work / "saved" / name, work / "loaded" / name
        if not a.is_file() or not b.is_file():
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
    if not far and not args.keep and work.resolve().parent == root:
        shutil.rmtree(work)
    return 1 if far else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except OSError as error:
        sys.exit(f"state_test: {error}")
