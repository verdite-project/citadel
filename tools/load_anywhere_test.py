#!/usr/bin/env python3
"""Loads asked for wherever the game can be (docs/QUICK_SAVES.md, "Where a load is taken"), headless.

First the scripted walk makes a save in the first area: a quick save, kept in save slot 2 with its exact state and in
slot 1 without it, and a save state. Then each place below is reached by presses or the game's own menu requests (--event), and a load is
asked for there by each route: "image" (the game's save), "exact" (the save's state) and "state" (F7). Two
seconds after it, and to the end, the player must be in the saved area, at the saved place, with the saved HP. The
place itself is checked too: a run whose event was refused, or which was not where its row says, fails.

Then a save written to the memory card (--card) with loads asked for all through it: each must wait, the card's files must be
those of an undisturbed save, and the load must follow. Last, ten loads in a row in one run: out of a movie, then out
of the game over screen nine times.

    tools/load_anywhere_test.py --disc ISO [--build out/linux-clang] [--work out/load_anywhere] [--jobs 2] [--only NAME,...]
"""
import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

NEW_GAME = ["600:circle", "1500:start", "1800:circle", "2400:circle", "3000:circle", "3300:cross", "3600:cross",
            "4300:start"]
# the same with saves there: past LOAD GAME, and NEW SLOT chosen
NEXT_GAME = NEW_GAME[:2] + ["1700:up", "1800:circle", "2050:circle"] + NEW_GAME[3:]
SAVE_AT = 5000
# a start area whose creatures kill a player who stands still (dead by vblank 4530)
DEADLY = ["--start-area", "64"]
IN_PLAY = ["--quick-load", "5:1"]  # the save image, asked for at once: in play from about vblank 160
ROUTES = ("image", "exact", "state")


class Place:
    """Where a load is asked for: at vblank `at`, reached by presses and args. `movie`: a movie must be playing;
    `dead`: the player must be dead."""

    def __init__(self, name, at, press=(), args=(), movie=False, dead=False):
        self.name, self.at, self.press, self.args, self.movie, self.dead = name, at, list(press), list(args), movie, dead


def new_game(name, at, **more):
    return Place(name, at, NEXT_GAME, more.pop("args", ()), **more)


def event(name, number, *press, at=1700, args=()):
    return Place(name, at, press, IN_PLAY + ["--event", f"1400:{number}"] + list(args))


STATUS = 20
PLACES = [
    new_game("logo", 250), new_game("opening movie", 560, movie=True), new_game("push start", 1000),
    new_game("title menu", 1700), new_game("options", 2700), new_game("prologue movie", 3900, movie=True),
    new_game("loading 1", 4316), new_game("loading 2", 4330), new_game("first frames", 4350),
    # as the player gets control: sounds playing and a sound bank still loading (a session restarted then crashed)
    *(new_game(f"control {n}", at) for n, at in enumerate((4384, 4388, 4392, 4398), 1)),
    Place("attract movie", 4900, NEW_GAME[:1], movie=True),
    Place("load screen", 2000, ["600:circle", "1500:start", "1800:circle"]),
    Place("load screen's saves", 2250, ["600:circle", "1500:start", "1800:circle", "2050:circle"]),
    Place("load screen fading out", 2320, ["600:circle", "1500:start", "1800:circle", "2050:circle", "2300:circle"]),
    Place("new game's slots", 2000, ["600:circle", "1500:start", "1700:up", "1800:circle"]),
    Place("card load screen", 1900, ["600:circle", "1500:start", "1650:down", "1700:circle"], ["--card"]),
    Place("card load message", 2000, ["600:circle", "1500:start", "1650:down", "1700:circle", "1850:circle"], ["--card"]),
    Place("play", 1700, (), IN_PLAY),
    event("pause", 19), event("status", STATUS), event("items", STATUS, "1550:circle"),
    event("equipment", STATUS, "1500:down", "1550:circle"),
    event("databook", STATUS, "1480:down", "1510:down", "1550:circle"),
    event("databook page", STATUS, "1480:down", "1510:down", "1550:circle", "1650:circle", at=1800),
    event("map sheet", 17), event("merchant", 31), event("shop", 31, "1550:circle"), event("message", 36),
    event("save screen", 10), event("save screen's question", 10, "1550:down", "1600:circle"),
    event("save made", 10, "1600:circle"), event("card save screen", 10, args=["--card"]),
    event("game over fading in", 40, at=1430), event("game over", 40, at=1900),
    new_game("just killed", 4535, args=DEADLY, dead=True), new_game("dying", 4600, args=DEADLY, dead=True),
    new_game("death fade", 4700, args=DEADLY, dead=True), new_game("game over after a death", 5200, args=DEADLY, dead=True),
    new_game("ending movie", 5700, args=["--event", "5200:41"], movie=True),
]


class Test:
    def __init__(self, args):
        self.args = args
        self.work = os.path.abspath(args.work)
        self.exe = os.path.abspath(os.path.join(args.build, "citadel"))
        self.seed = os.path.join(self.work, "seed")

    def run(self, name, frames, press, extra, seeded=True):
        data = os.path.join(self.work, "runs", re.sub(r"\W+", "-", name))
        if seeded:
            shutil.copytree(self.seed, data)
        else:
            os.makedirs(data)
        env = dict(os.environ, STA_DATA_DIR=data, STA_HIDDEN_WINDOW="1", SDL_AUDIODRIVER="dummy")
        command = [self.exe, "--disc", self.args.disc, "--saves", os.path.join(data, "saves"), "--headless", "--fast",
                   "--clock", "2026-01-01T12:00:00", "--trace-player", "25", "--frames", str(frames)] + list(extra)
        for p in press:
            command += ["--press", p]
        result = subprocess.run(command, env=env, capture_output=True, text=True, errors="replace",
                                timeout=self.args.timeout)
        with open(data + ".log", "w", encoding="utf-8") as log:
            log.write(result.stderr)
        return result.returncode, result.stderr, data

    def make_save(self):
        code, log, data = self.run("save", SAVE_AT + 200, NEW_GAME,
                                   ["--quick-save-at", str(SAVE_AT), "--state-save-at", f"{SAVE_AT + 60}:0"], False)
        saved = re.search(r"quick: saved .*: area (\d+) at (-?\d+),-?\d+,(-?\d+), HP (\d+)/", log)
        if code != 0 or not saved:
            sys.exit("no save was made: see " + data + ".log")
        self.saved = tuple(int(n) for n in saved.groups())
        made = os.path.join(data, "saves", "slot01", "quick")
        for slot, files in ((1, ["q0.staquick"]), (2, ["q0.staquick", "q0.stastate"])):
            folder = os.path.join(self.seed, "saves", f"slot{slot:02d}", "quick")
            os.makedirs(folder)
            for name in files:
                shutil.copy2(os.path.join(made, name), folder)
        shutil.copytree(os.path.join(data, "states"), os.path.join(self.seed, "states"))

    def players(self, log):
        """(vblank, area, x, z, HP) at each --trace-player line"""
        return [(int(v), int(area), int(x), int(z), int(hp)) for v, x, z, area, hp in
                re.findall(r"player at vblank (\d+): (-?\d+) -?\d+ (-?\d+), area (\d+), HP (-?\d+)", log)]

    def as_saved(self, player):
        area, x, z, hp = self.saved
        return player[1] == area and abs(player[2] - x) <= 2 and abs(player[3] - z) <= 2 and player[4] == hp

    def ask(self, route, at):
        return {"image": ["--quick-load", f"{at}:1"], "exact": ["--quick-load", f"{at}:2"],
                "state": ["--state-load", f"{at}:0"]}[route]

    def one(self, job):
        place, route = job
        args, ask = list(place.args), self.ask(route, place.at)
        if route != "state" and "--quick-load" in args:  # one list for both of the run's loads
            args[args.index("--quick-load") + 1] += "," + ask[1]
            ask = []
        # an exact state brings its own vblank count, and the script's never goes back
        settled = (place.at if route == "image" else max(place.at, SAVE_AT + 60)) + 175
        code, log, _ = self.run(f"{place.name} {route}", settled + 400, place.press, args + ask)
        wrong = []
        if code != 0:
            wrong.append(f"exit code {code}")
        if "--event" in args and re.findall(r"event \d+ at vblank \d+: (\w+)", log) != ["requested"]:
            wrong.append("the game did not take the event")
        if place.movie and "movie: ended by a load" not in log:
            wrong.append("no movie was playing")
        before = [p for p in self.players(log) if p[0] <= place.at]
        if place.dead and (not before or before[-1][4] != 0):
            wrong.append("the player was not dead")
        after = [p for p in self.players(log) if p[0] >= settled]
        if not after or not all(self.as_saved(p) for p in after):
            wrong.append(f"not back as saved: {after[-1:]}")
        return f"{place.name}, {route}", wrong

    def card(self, at, route):
        """a save to the card's first file, its write begun about vblank 2021; a load asked for at `at` (None: none)"""
        args = IN_PLAY + ["--event", "1400:10", "--card"]
        if at is not None:
            ask = self.ask(route, at)
            if route != "state":
                args[1] += "," + ask[1]
            else:
                args += ask
        # past the exact state's own vblanks
        code, log, data = self.run(f"card {at} {route}", SAVE_AT + 700,
                                   ["1550:left", "1650:circle", "1850:circle", "2000:circle"], args)
        files = {}
        for folder, _, names in os.walk(os.path.join(data, "saves", "mc0")):
            for name in names:
                path = os.path.join(folder, name)
                with open(path, "rb") as f:
                    files[os.path.relpath(path, data)] = hashlib.md5(f.read()).hexdigest()
        return code, log, files

    def card_job(self, job):
        at, route = job
        code, log, files = self.card(at, route)
        wrong = []
        if code != 0:
            wrong.append(f"exit code {code}")
        if files != self.whole_card:
            wrong.append("the card's files are not an undisturbed save's")
        if "waits until the memory card save is done" not in log:
            wrong.append("the load did not wait")
        done = {"image": "Quick loaded Slot 1", "exact": "Quick loaded Slot 2", "state": "State loaded from slot 0"}[route]
        if log.count(done) != (2 if route == "image" else 1) or not self.as_saved(self.players(log)[-1]):
            wrong.append("the load did not follow")
        return f"a card write, {route} at {at}", wrong

    def chain(self, route):
        """ten loads in one run: out of the opening movie, then nine out of the game over screen (the game's request
        for it, --event 40)"""
        first = 560 if route == "image" else SAVE_AT + 200
        base = first if route == "image" else SAVE_AT + 200
        loads = [560] + [base + 700 * n for n in range(1, 10)]
        events = [f"{base + 700 * n - 300}:40" for n in range(1, 10)]
        slot = 1 if route == "image" else 2
        code, log, _ = self.run(f"chain {route}", loads[-1] + 500, NEW_GAME[:1],
                                ["--quick-load", ",".join(f"{v}:{slot}" for v in loads)] +
                                [word for e in events for word in ("--event", e)])
        wrong = []
        if code != 0:
            wrong.append(f"exit code {code}")
        if log.count(f"Quick loaded Slot {slot}") != len(loads):
            wrong.append(f"{log.count(f'Quick loaded Slot {slot}')} of {len(loads)} loads done")
        if len(re.findall(r"event 40 at vblank \d+: requested", log)) != len(events):
            wrong.append("the game over was not reached each time")
        if not self.players(log) or not self.as_saved(self.players(log)[-1]):
            wrong.append("not back as saved")
        return f"ten loads in a row, {route}", wrong

    def main(self):
        shutil.rmtree(self.work, ignore_errors=True)
        os.makedirs(self.work)
        self.make_save()
        only = [n.strip() for n in self.args.only.split(",")] if self.args.only else None
        want = lambda name: only is None or name in only
        jobs = [(self.one, (place, route)) for place in PLACES if want(place.name) for route in ROUTES]
        if want("card write"):
            code, _, self.whole_card = self.card(None, "none")
            if code != 0 or len(self.whole_card) < 5:
                sys.exit("the undisturbed card save was not written")
            jobs += [(self.card_job, (at, route)) for at in (2025, 2035, 2045) for route in ROUTES]
        if want("chain"):
            jobs += [(self.chain, route) for route in ("image", "exact")]
        failed = 0
        with ThreadPoolExecutor(self.args.jobs) as pool:
            for name, wrong in pool.map(lambda job: job[0](job[1]), jobs):
                print(("FAIL  " if wrong else "ok    ") + name + "".join(": " + w for w in wrong), flush=True)
                failed += bool(wrong)
        print(f"{failed} of {len(jobs)} failed" if failed else f"all {len(jobs)} passed")
        return 1 if failed else 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--disc", required=True)
    parser.add_argument("--build", default="out/linux-clang")
    parser.add_argument("--work", default="out/load_anywhere")
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--timeout", type=int, default=300)
    parser.add_argument("--only")
    sys.exit(Test(parser.parse_args()).main())
