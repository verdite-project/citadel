#!/usr/bin/env python3
"""Quick saves checked end to end (docs/QUICK_SAVES.md): the scripted walk into the first area is run three times.

1. plain, dumping pictures after SAVE_AT;
2. the same with a quick save at SAVE_AT: it must be written, and the pictures the same as the plain run's byte for
   byte (a quick save leaves no trace in the game);
3. the same again, loading the quick save in play 100 vblanks later: this build made its exact save state, so the
   load must be exact (the state);
then a fourth run loads it from the title screen (exact again); a fifth takes five quick saves in a row, of which
the save slot keeps the newest three with their states, and a sixth loads one of them by its file (exact); a
seventh, with the newest one's state removed, loads its save image from the title screen: the player must come back
where saved (the game puts him within a step). Each run starts without saves (the walk is New Game's without the
choice of a slot) or with an earlier run's. Each run's log is in the work folder.

    tools/quick_test.py --disc ISO [--build out/linux-clang] [--save-at 5600] [--work out/quick_test] [--keep]
"""
import argparse
import filecmp
import os
import shutil
import subprocess
import sys

# the walk into the first area (docs/plans/holyland-features-loop.md), as far as play
WALK = ["600:circle", "1500:start", "1800:circle", "2400:circle", "3000:circle", "3300:cross", "3600:cross",
        "4300:start", "5400:lup:700"]
TITLE = ["600:circle", "1500:start"]


def run(args, work, name, frames, presses, extra, dump_at=(), saves=None):
    """saves: the run whose saves this one has (none: its own, empty)"""
    env = dict(os.environ, STA_DATA_DIR=os.path.join(work, "data"))
    dump = os.path.join(work, name)
    command = [os.path.join(args.build, "citadel"), "--disc", args.disc, "--saves", os.path.join(work, "saves", saves or name),
               "--headless", "--fast", "--frames", str(frames)] + extra
    if dump_at:
        os.makedirs(dump, exist_ok=True)
        command += ["--dump-frames", dump, "--dump-at", ",".join(str(v) for v in dump_at)]
    for press in presses:
        command += ["--press", press]
    result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=args.timeout)
    with open(dump + ".log", "w") as log:
        log.write(result.stderr)
    lines = [line for line in result.stderr.splitlines()
             if "quick:" in line or "state:" in line or "fatal" in line or "runtime error" in line or "AddressSanitizer" in line]
    for line in lines:
        print("  " + line)
    bad = result.returncode != 0 or any("runtime error" in l or "AddressSanitizer" in l for l in lines)
    return lines, bad


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--disc", required=True)
    parser.add_argument("--build", default="out/linux-clang")
    parser.add_argument("--save-at", type=int, default=5600)
    parser.add_argument("--work", default="out/quick_test")
    parser.add_argument("--timeout", type=int, default=900)
    parser.add_argument("--keep", action="store_true")
    args = parser.parse_args()

    work = os.path.abspath(args.work)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    after = [args.save_at + d for d in (50, 150, 300)]
    frames = after[-1] + 1
    failed = []
    exact = lambda lines: any("exactly (its save state)" in l for l in lines) and any("state: loaded" in l for l in lines)
    ring = lambda name: os.path.join(work, "saves", name, "slot01", "quick")

    print("plain")
    _, bad = run(args, work, "plain", frames, WALK, [], after)
    if bad:
        failed.append("the plain run did not end well")
    print(f"quick save at {args.save_at}")
    lines, bad = run(args, work, "saved", frames, WALK, ["--quick-save-at", str(args.save_at)], after)
    if bad or not os.path.exists(os.path.join(ring("saved"), "q0.staquick")):
        failed.append("no quick save written")
    for v in after:
        name = f"frame_{v:06d}.png"
        if not filecmp.cmp(os.path.join(work, "plain", name), os.path.join(work, "saved", name), shallow=False):
            failed.append(f"picture {v} differs after the quick save")
    print(f"loaded in play at {args.save_at + 100}")
    lines, bad = run(args, work, "in_play", frames, WALK,
                     ["--quick-save-at", str(args.save_at), "--quick-load", f"{args.save_at + 100}:0"])
    if bad or not exact(lines):
        failed.append("the load in play was not exact")
    print("loaded from the title screen")
    lines, bad = run(args, work, "title", 2600, TITLE, ["--quick-load", "0"], saves="saved")
    if bad or not exact(lines):
        failed.append("the load from the title screen was not exact")
    print("five quick saves in a row: the slot keeps the newest three, each with its state and picture")
    saves = ",".join(str(args.save_at + 10 * i) for i in range(5))
    lines, bad = run(args, work, "ring", args.save_at + 100, WALK, ["--quick-save-at", saves])
    written = [l.split("quick: saved ")[1].split(": area")[0][-11:-9] for l in lines if "quick: saved " in l]
    kept = sorted(os.listdir(ring("ring"))) if os.path.isdir(ring("ring")) else []
    print(f"  written {written}, kept {kept}")
    if bad or written != ["q0", "q1", "q2", "q0", "q1"] or \
            kept != sorted(f"q{n}.{end}" for n in range(3) for end in ("staquick", "stastate", "stathumb")):
        failed.append("the slot did not keep the newest three with their states")
    else:
        print("loaded from the title screen by its file: the oldest of them")
        lines, bad = run(args, work, "title_file", 2600, TITLE,
                         ["--quick-load", os.path.join(ring("ring"), "q2.staquick")], saves="ring")
        if bad or not exact(lines):
            failed.append("the save did not load exactly by its file")
    print("loaded from the title screen, its exact state removed: the save image")
    os.remove(os.path.join(ring("saved"), "q0.stastate"))
    lines, bad = run(args, work, "title_image", 2600, TITLE, ["--quick-load", "0"], saves="saved")
    if bad or not any("quick: loaded: " in l and "not area" not in l for l in lines):
        failed.append("the save image's load from the title screen did not put the player back")

    for f in failed:
        print("FAIL: " + f)
    if not failed:
        print("all passed")
        if not args.keep:
            shutil.rmtree(work)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
