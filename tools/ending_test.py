#!/usr/bin/env python3
"""The end of the game, from the last creature's death to play again, headless.

A new game begins in the last map file and is put beside its last creature. The creature's own script starts the fight,
--kill ends it as the player's last blow does, and from there on the game runs by itself: the creature's script, the
session's end (Game_RequestTitle), the movie, the credits and the clear data's save screen. (--event 41 only opens the
ending's menu over the running game: the session is not ended and no clear data is made.)

  save   the clear data written to the memory card, back to the title, loaded: in play in the first area, and the file
         says new game plus
  quit   not saved, back to the title, a new game begun
  movie  (with --long) the ending movie left to play to its end before the credits

The first two skip the movie. "save" and "quit" run with each of --draw native and ps2. The game's data folder, its
settings and its saves are new ones under --work.

    tools/ending_test.py --disc ISO [--exe out/linux-clang/citadel] [--work out/ending_test] [--jobs 2] [--long]
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

from sta_runs import CLOCK, NEW_GAME, find_disc, find_exe, presses

LAST_MAP, LAST_CREATURE = 150, 91
FIGHT = ["--start-area", str(LAST_MAP), "--place", "4900:0,-25900,-900,3.14", "--kill", f"5000:{LAST_CREATURE}"]


def circles(first, last):
    """the texts of the creature's scenes read on; past vblank 5900 the movie is skipped too"""
    return [f"{v}:circle" for v in range(first, last, 40)]


SKIPPED = circles(5100, 6600)  # the credits end about vblank 13400
# name: presses, frames, where the player must be at the end (x, z)
RUNS = {
    # card, slot, "save?", "saved", then out to the title, "load game", card, slot, "load?", "loaded"
    "save": (SKIPPED + ["13600:circle", "13720:circle", "13840:circle", "13960:circle", "14160:circle", "14300:cross",
                        "14500:cross", "15500:circle", "15900:circle", "16100:circle", "16400:circle", "16700:circle",
                        "17000:circle", "17300:circle"], 18600, (-2450, 7400)),
    # (--start-area holds for this new game too)
    "quit": (SKIPPED + ["13600:circle", "13800:cross", "14100:circle", "14600:circle", "14900:circle",
                        "15500:circle", "16100:circle", "16400:cross", "16700:cross", "17400:start"], 18600,
             (0, -4000)),
    "movie": (circles(5100, 5881), 17500, None),
}
FLAGS = 0x32  # GAMEDATA0: a word, the player's chunk header (0x20), then PlayerSummary: new_game_plus and location


def play(args, name, draw):
    script, frames, end = RUNS[name]
    data = os.path.join(args.work, f"{name}-{draw}")
    os.makedirs(os.path.join(data, "saves"))
    command = [args.exe, "--disc", args.disc, "--saves", os.path.join(data, "saves"), "--headless", "--fast",
               "--clock", CLOCK, "--renderer", "scene", "--draw", draw, "--trace-player", "100",
               "--frames", str(frames)] + FIGHT + presses(NEW_GAME + script)
    env = dict(os.environ, STA_DATA_DIR=data, STA_HIDDEN_WINDOW="1", SDL_AUDIODRIVER="dummy")
    result = subprocess.run(command, env=env, capture_output=True, text=True, errors="replace", timeout=args.timeout)
    log = result.stderr
    with open(os.path.join(data, "log.txt"), "w", encoding="utf-8") as f:
        f.write(" ".join(command) + "\n" + log)

    wrong = []
    if result.returncode != 0:
        wrong.append(f"exit code {result.returncode}")
    ending = log.find("ENDING.PSS")
    if f"creature {LAST_CREATURE} killed" not in log or ending < 0:
        wrong.append("the ending was not reached")
    elif "music: the stream" not in log[ending:]:
        wrong.append("the credits did not begin")
    if end is not None:
        players = [(int(v), int(x), int(z)) for v, x, z in
                   re.findall(r"player at vblank (\d+): (-?\d+) -?\d+ (-?\d+)", log[max(ending, 0):])]
        if not players or players[-1][0] != frames or max(abs(players[-1][1] - end[0]),
                                                          abs(players[-1][2] - end[1])) > 5:
            wrong.append("not in play at the end")
    if name == "save":
        try:
            with open(os.path.join(data, "saves", "mc0", "BISLPS-25217", "GAMEDATA0"), "rb") as f:
                if tuple(f.read()[FLAGS:FLAGS + 2]) != (1, 10):
                    wrong.append("the save is not a new game plus in the first area")
        except OSError:
            wrong.append("no clear data on the card")
    return f"{name}, --draw {draw}", wrong


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--disc")
    parser.add_argument("--exe")
    parser.add_argument("--work", default=os.path.join("out", "ending_test"))
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--timeout", type=int, default=600)
    parser.add_argument("--long", action="store_true", help="also a run with the whole ending movie")
    args = parser.parse_args()
    args.exe = os.path.abspath(args.exe or find_exe())
    args.disc = os.path.abspath(find_disc(args.disc))
    args.work = os.path.abspath(args.work)
    if os.path.exists(args.work):
        if not os.path.exists(os.path.join(args.work, ".ending_test")):
            sys.exit(f"{args.work} is not a folder this test made: remove it or pass another --work")
        shutil.rmtree(args.work)
    os.makedirs(args.work)
    open(os.path.join(args.work, ".ending_test"), "w").close()

    jobs = [(name, draw) for name in ("save", "quit") for draw in ("native", "ps2")]
    if args.long:
        jobs.append(("movie", "native"))
    failed = 0
    with ThreadPoolExecutor(args.jobs) as pool:
        for name, wrong in pool.map(lambda job: play(args, *job), jobs):
            print(f"{'FAILED' if wrong else 'ok    '} {name}{': ' + '; '.join(wrong) if wrong else ''}", flush=True)
            failed += bool(wrong)
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
