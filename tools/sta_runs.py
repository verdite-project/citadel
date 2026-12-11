"""Running the game for the test tools (frame_test.py, motion_compare.py, game_speed.py, ...): where the program is,
the scripted walk, and a run headless with a fixed clock and an empty memory card, so every run is the same.

Holyland's tools each carry this; here it is one module (Citadel has no pad scripts: its inputs are --press lists).
"""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLOCK = "2026-01-01T12:00:00"

# The scripted walk (docs/SCENE_RENDERER.md): the title, a new game, the prologue's menus, then into the first area,
# a left turn and on
WALK = ["600:circle", "1500:start", "1800:circle", "2400:circle", "3000:circle", "3300:cross", "3600:cross",
        "4300:start", "5400:lup:700", "6200:rleft:240", "6600:lup:1500"]


# The map files a new game can begin in (--start-area N, at the file's own start): the ones on the disc, found by
# trying 0 to 159 (2026-12-08). In 41, 42, 52, 64 and 80 creatures kill the player before vblank 5600.
AREAS = [10, 11, 12, 13, 22, 33, 40, 41, 42, 43, 50, 51, 52, 53, 60, 61, 62, 63, 64, 70, 71, 80, 81, 82, 83, 90, 91, 92]
# The presses that start a new game (the walk's, up to its last menu press): the area is loaded by vblank 4800
NEW_GAME = WALK[:8]
IN_AREA = 4800


def find_exe(name="citadel"):
    for preset in ("linux-clang", "linux-gcc", "windows-clang"):
        for file in (name, name + ".exe"):
            path = os.path.join(ROOT, "out", preset, file)
            if os.path.exists(path):
                return path
    sys.exit("no %s under out/: build it or pass --exe" % name)


def find_disc(given):
    disc = given or os.environ.get("STA_DISC")
    if not disc:
        default = os.path.join(ROOT, "..", "sta-decomp", "baserom", "sta_jp.iso")
        disc = default if os.path.exists(default) else None
    if not disc:
        sys.exit("pass --disc or set STA_DISC")
    return disc


def presses(script):
    """--press arguments for a list of V:BUTTON[:HOLD]"""
    out = []
    for p in script:
        out += ["--press", p]
    return out


def run(exe, disc, frames, args, log_path=None, headless=True, fast=True, env=None):
    """The game run for `frames` vblanks with `args`; its output (stdout and stderr) returned. A fresh empty memory card
    each run. Exits the tool when the program fails."""
    saves = tempfile.mkdtemp(prefix="sta_saves_")
    cmd = [exe, "--disc", disc, "--frames", str(frames), "--clock", CLOCK, "--saves", saves]
    cmd += ["--headless"] if headless else []
    cmd += ["--fast"] if fast else []
    cmd += args
    try:
        result = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace",
                                env=dict(os.environ, **(env or {})))
    finally:
        shutil.rmtree(saves, ignore_errors=True)
    if log_path:
        with open(log_path, "w") as f:
            f.write(" ".join(cmd) + "\n" + result.stdout)
    if result.returncode != 0:
        sys.stdout.write(result.stdout[-4000:])
        sys.exit("the program exited with %d: %s" % (result.returncode, " ".join(cmd)))
    return result.stdout
