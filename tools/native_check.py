#!/usr/bin/env python3
"""Check the native renderer without a person: every test tool that covers it, one verdict.

    tools/native_check.py --out DIR [--disc ISO] [--exe EXE] [--stages a,b|list] [--quick]
                          [--jobs N]

Exits 0 only when every stage passed. DIR/report.md has a row a stage, DIR/<stage>_<part>.log what each part printed.

Stages:
  shader    the vertex shader against the C maths on the GPU, at the renderer's start (STA_SCENE_MODEL_CHECK)
  coverage  nothing emulated: no VU1 run, GS packet or GS memory read, over the walk, 28 areas and the menus
  textures  each file texture against the GS's decoder, each material against the GS's registers
  same_game the player stands in the same places as with --draw ps2: the drawing does not change the game
  geometry  the native draws against VU1's, picture by picture, with the filtering and fog set alike
  motion    the poses made between game frames against the game's own (STA_MOTION_CHECK), over random play: near them,
            no limb stretched, nothing that moves left out
  menus     each menu's pieces between game frames start from their own places in the frame before (menu_motion_test.py)
  fog       no flash, and the same picture at the same moment at 60, 120 and 240 Hz
  states    a save state loaded while native draws are pending
  repeat    the same run twice gives the same pictures byte for byte
  few_sets  the pictures with descriptor pools of 5 sets, filled at once, the same as with the usual ones
  saves     the ending played to its save screen, saved to the card and loaded; and left without a save
  slow_gpu  on Mesa's software renderer, far too slow for it, the game at 60 Hz as fast as at 30
  wander    random walking, fighting and menus from each area's start: under ASan and UBSan where that build is, with
            nothing left to the PS2's way, and once more with each draw compared with the PS2's state
  pictures  the same wandering drawn natively and the PS2's way, in the same light: nothing missing, nothing extra
  vulkan    the validation layer, synchronization included, over a stretch of play

--quick keeps each stage and plays fewer areas. The parts of the stages run --jobs at a time. The pictures of a stage
that passed are deleted: they hold the game's art and take gigabytes.
"""
import argparse
import concurrent.futures
import filecmp
from functools import partial
import os
from pathlib import Path
import random
import re
import shutil
import subprocess
import sys
import time

import numpy
from PIL import Image

import menu_motion_test
import motion_compare
import native_census
import sta_runs

TOOLS = Path(__file__).resolve().parent
PART_SECONDS = 600
# The PS2's filtering, fog and screen passes on both sides, so that what is left to differ is the geometry
# (docs/NATIVE_RECORDS.md, Visual review)
GEOMETRY_ONLY = {"STA_NATIVE_MATERIALS": "0", "STA_TEXTURE_UPLOAD_FALLBACK": "1", "STA_SCREEN_RECORD_FALLBACK": "1"}
WANDER_VBLANKS = 2400
# The motion stage: how far off a joint may be on average, of what it would be unmoved; how many bones may be more than a
# unit too long or short; how many batches left where the frame has them, though they were in the frame before
MOTION_OFF, MOTION_STRETCHED, MOTION_CUT = 0.5, 0.001, 0.001
# The pictures stage: a picture is averaged to blocks of 4 by 4, and a block is unlike when a colour is more than
# BLOCK_LEVELS off. With the filtering and blending alike a few blocks of the 17,920 are (a wall lit along the wrong
# diagonal made 160). As played, sharper textures alone make up to 546 (area 13's grass, whole blades where the PS2
# draws dashes), and a layer of moss lost from a pillar made 865.
# Set aside, since native differs in them on purpose: the light (STA_SAME_LIGHT), and glows so near the eye that their
# places wrap on the PS2 and they go out at once, where native lets them fade (area 43's mist). The textures, geometry
# and wander stages check the glows.
SAME_PICTURE = {"STA_SAME_LIGHT": "1", "STA_BILLBOARD_RECORD_FALLBACK": "1"}
PICTURES_EVERY, BLOCK_LEVELS = 49, 20
PICTURE_KINDS = {"alike": ({**GEOMETRY_ONLY, **SAME_PICTURE}, 60), "played": (SAME_PICTURE, 700)} # (blocks unlike at most)
# What the hands do while wandering: in the world, and once SELECT has opened the menus
WANDER = {"lup": 12, "rleft": 5, "rright": 5, "lleft": 2, "lright": 2, "ldown": 1, "rup": 1, "rdown": 1, "l1": 4, "r1": 4,
          "l2": 1, "r2": 1, "circle": 4, "square": 2, "triangle": 2, "start": 1, "select": 1}
MENUS = {"up": 3, "down": 5, "left": 2, "right": 2, "circle": 4, "square": 1, "triangle": 1, "cross": 1}
# A load and each change of resolution make the surfaces drawn into anew, once, from the GS memory they were kept in:
# up to 13 MB each time, with the pictures between. Nothing else may read it.
REBUILT_BYTES = 40_000_000
# How the picture is made meanwhile: one of each, by the seed (the PS2's own first)
WANDER_PICTURES = (
    (["--frame-rate", "60"], ["--frame-rate", "30"], ["--frame-rate", "144"], ["--frame-rate", "240"]),
    ([], ["--widescreen"], ["--widescreen=21:9"], ["--widescreen=32:9", "--widescreen-hud-centred"]),
    ([], ["--fov", "50"], ["--fov", "110"]),
    ([], ["--scale", "2"], ["--ps2-scanout"],
     ["--antialias", "smaa", "--anisotropy", "16"], ["--antialias", "fxaa", "--flicker-filter"]),
    ([], ["--automap"], ["--hud-fade", "hide", "--extended-stats"], ["--game-speed", "1.5"]),
)
SOFTWARE_VULKAN = Path("/usr/share/vulkan/icd.d/lvp_icd.x86_64.json")
# SDL's own swapchain semaphores, not the renderer's
KNOWN_VALIDATION = ("VUID-vkQueueSubmit-pSignalSemaphores-00067",)


class Failed(Exception):
    """A stage's reason for failing"""


class Checks:
    """Each stage is a method that returns its parts: functions that depend on nothing but themselves, so that
    several can run at once. A part returns what it found and raises Failed when that is wrong."""

    def __init__(self, args):
        self.args = args
        self.folder = args.out

    def tool(self, name, script, *options, env=None):
        """One of the test tools, its output kept in its own log; its exit code is the verdict"""
        command = [sys.executable, str(TOOLS / script), "--exe", self.args.exe, "--disc", self.args.disc,
                   *map(str, options)]
        with (self.folder / f"{name}.log").open("w") as log:
            log.write(" ".join(command) + "\n")
            log.flush()
            result = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, timeout=PART_SECONDS,
                                    env={**os.environ, **(env or {})})
        if result.returncode != 0:
            raise Failed(f"{name}: {script} exited with {result.returncode}")

    def play(self, name, frames, options, env=None):
        """The game itself for `frames` vblanks: its output"""
        folder = self.folder / name
        folder.mkdir(parents=True)
        return sta_runs.run(self.args.exe, self.args.disc, frames, ["--renderer", "scene"] + options,
                            log_path=self.folder / f"{name}.log",
                            env={"STA_DATA_DIR": str(folder), **(env or {})})

    def area(self, name, number, first, last, options=(), env=None, draw="native"):
        """A new game in area `number`, turned and walked, its pictures from vblank `first` up to `last` kept"""
        presses = sta_runs.presses(sta_runs.NEW_GAME + [f"{sta_runs.IN_AREA + 20}:rleft:90",
                                                        f"{sta_runs.IN_AREA + 130}:lup:150"])
        dumps = ["--dump-frames", str(self.folder / name), "--dump-at", ",".join(map(str, range(first, last)))]
        return self.play(name, last + 2, ["--draw", draw, "--start-area", str(number), *dumps, *options, *presses],
                         env)

    def areas(self, few, many):
        return few if self.args.quick else many

    def shader(self):
        def part():
            log = self.play("shader", 30, ["--draw", "native"], {"STA_SCENE_MODEL_CHECK": "1"})
            found = re.search(r"(\d+) vertices of \d+ .*, (\d+) unlike", log)
            if not found or int(found[2]):
                raise Failed(found[0] if found else "the check did not run")
            return int(found[1])
        return [part], "vertices alike"

    def coverage(self):
        def part(case):
            out = self.folder / f"coverage_{case}"
            self.tool(f"coverage_{case}", "native_census.py", "--out", out, "--jobs", 1, "--strict", "--cases", case)
            return 1
        cases = self.areas(["area_10", "area_22", "area_43", "area_70", "area_91", "menu_61"],
                           list(motion_compare.cases()))
        return [partial(part, c) for c in cases], "cases with nothing emulated"

    def textures(self):
        def part(area):
            log = self.area(f"textures_{area}", area, 5000, 5001,
                            env={"STA_MATERIAL_CHECK": "1", "STA_MODEL_TEXTURE_CHECK": "1"})
            return checked_draws(area, log)
        return [partial(part, a) for a in self.areas((10, 70), sta_runs.AREAS)], "draws with no mismatch"

    def same_game(self):
        def part(area):
            places = []
            for draw in ("native", "ps2"):
                log = self.area(f"same_game_{area}_{draw}", area, 5300, 5301, ["--trace-player", "10"], draw=draw)
                places.append(re.findall(r"player at vblank .*", log))
            if not places[0] or places[0] != places[1]:
                off = next((a for a, b in zip(*places) if a != b), "no trace")
                raise Failed(f"area {area}: the player's place differs first at {off}")
            return len(places[0])
        return ([partial(part, a) for a in self.areas((11, 22), (11, 12, 22, 43, 61, 70, 91))],
                "places of the player the same as with --draw ps2")

    def geometry(self):
        def part(case):
            self.tool(f"geometry_{case}", "native_motion.py", "--out", self.folder / f"geometry_{case}", "--cases",
                      case, "--frame-rate", 30, "--tile", 32, env=GEOMETRY_ONLY)
            return 32
        cases = self.areas(("boatman", "area_11"), ("boatman", "area_10", "area_11", "area_33", "area_70", "area_91"))
        return [partial(part, c) for c in cases], "pictures within the limits"

    def menus(self):
        def part(case):
            folder = self.folder / f"menus_{case}"
            self.tool(f"menus_{case}", "menu_motion_test.py", "--out", folder, "--cases", case, "--jobs", 1)
            return 1
        return [partial(part, c) for c in menu_motion_test.CASES], "menus moved piece by piece"

    def fog(self):
        def part():
            self.tool("fog", "native_fog_test.py", "--out", self.folder / "fog")
            return 384
        return [part], "pictures, no flash, the rates agree"

    def states(self):
        def part(area, save_at):
            work = self.folder / f"states_{area}"
            self.tool(f"states_{area}", "state_test.py", "--draw", "native", "--check-pending", "--area", area,
                      "--frame-rate", 60, "--save-at", save_at, "--until", save_at + 100, "--near", 3, "--work", work)
            return 1
        return ([partial(part, *s) for s in self.areas(((91, 5000),), ((91, 5000), (70, 5001), (22, 5000)))],
                "states restored")

    def repeat(self):
        def part(area):
            for turn in ("a", "b"):
                self.area(f"repeat_{area}_{turn}", area, 4990, 5010)
            first = sorted((self.folder / f"repeat_{area}_a").glob("frame_*.png"))
            if len(first) != 20:
                raise Failed(f"area {area}: {len(first)} pictures of 20")
            for path in first:
                if not filecmp.cmp(path, self.folder / f"repeat_{area}_b" / path.name, shallow=False):
                    raise Failed(f"area {area}: {path.name} differs between two runs")
            return len(first)
        return [partial(part, a) for a in self.areas((12,), (12, 63, 70))], "pictures the same twice"

    def motion(self):
        def part(area):
            last = sta_runs.IN_AREA + WANDER_VBLANKS
            log = self.play(f"motion_{area}", last,
                            ["--draw", "native", "--frame-rate", "60", "--start-area", str(area),
                             *sta_runs.presses(sta_runs.NEW_GAME + wandering(self.args.seed, area, last))],
                            {"STA_MOTION_CHECK": "1"})
            made = re.search(r"motion check: (\d+) moving joints, ([\d.]+) units off the game's own, ([\d.]+) had they not "
                             r"been moved; (\d+) bones, (\d+) stretched", log)
            batches = re.search(r"batches moved (\d+), cut (\d+), not in the frame before (\d+)", log)
            if not made or not batches:
                raise Failed(f"area {area}: no counts in the log")
            off, unmade, bones, stretched = float(made[2]), float(made[3]), int(made[4]), int(made[5])
            moved, cut = int(batches[1]), int(batches[2])
            if off > MOTION_OFF * unmade or stretched > MOTION_STRETCHED * bones or cut > MOTION_CUT * moved:
                raise Failed(f"area {area}, seed {self.args.seed}: joints {off:.2f} units off ({unmade:.2f} unmoved), "
                             f"{stretched} of {bones} bones stretched, {cut} of {moved} batches cut")
            return int(made[1])
        return [partial(part, a) for a in self.areas((12, 13, 63), sta_runs.AREAS)], "moving joints near the game's own"

    def few_sets(self):
        def part(draw):
            for name, sets in (("few", "5"), ("usual", "4096")):
                self.area(f"few_sets_{draw}_{name}", 91, 5000, 5004, ["--anisotropy", "16", "--scale", "2"],
                          {"STA_SCENE_SETS_PER_POOL": sets}, draw)
            pictures = sorted((self.folder / f"few_sets_{draw}_few").glob("frame_*.png"))
            for path in pictures:
                if not filecmp.cmp(path, self.folder / f"few_sets_{draw}_usual" / path.name, shallow=False):
                    raise Failed(f"--draw {draw}: {path.name} differs")
            if len(pictures) != 4:
                raise Failed(f"--draw {draw}: {len(pictures)} pictures of 4")
            return len(pictures)
        return [partial(part, d) for d in ("native", "ps2")], "pictures the same"

    def saves(self):
        def part():
            self.tool("saves", "ending_test.py", "--work", self.folder / "saves")
            return 4
        return [part], "endings played, saved and loaded"

    def slow_gpu(self):
        if not SOFTWARE_VULKAN.exists():
            raise Failed(f"no {SOFTWARE_VULKAN}: install Mesa's software Vulkan driver")
        slow = {"VK_DRIVER_FILES": str(SOFTWARE_VULKAN), "LP_NUM_THREADS": "2"}
        play = ["--draw", "native", "--start-area", "70", *sta_runs.presses(sta_runs.NEW_GAME)]

        def part():
            state = self.folder / "slow_gpu"
            state.mkdir()
            self.play("slow_gpu/save", 4802, [*play, "--state-save-at", "4800"], slow)

            def timed(rate):
                """seconds of play, both rates at once so that they share the computer alike"""
                folder = state / str(rate)
                shutil.copytree(state / "save" / "states", folder / "states")
                began = time.monotonic()
                log = sta_runs.run(self.args.exe, self.args.disc, 5100,
                                   ["--renderer", "scene", *play, "--state-load", "0", "--frame-rate", str(rate)],
                                   log_path=self.folder / f"slow_gpu_{rate}.log", headless=False, fast=False,
                                   env={**slow, "STA_DATA_DIR": str(folder), "STA_HIDDEN_WINDOW": "1",
                                        "SDL_AUDIODRIVER": "dummy"})
                return time.monotonic() - began, log
            with concurrent.futures.ThreadPoolExecutor(2) as pool:
                (at_30, _), (at_60, log) = pool.map(timed, (30, 60))
            if at_30 < 1.15 * 300 / 59.94:
                raise Failed(f"not slow: 300 vblanks at 30 Hz took {at_30:.1f} s")
            if at_60 > 1.3 * at_30 or "the renderer behind the game" not in log:
                raise Failed(f"300 vblanks took {at_60:.1f} s at 60 Hz, {at_30:.1f} s at 30")
            return round(100 * at_30 / at_60)
        return [part], "% of the 30 Hz speed at 60 Hz"

    def pictures(self):
        def part(area):
            last = sta_runs.IN_AREA + WANDER_VBLANKS
            moments = range(sta_runs.IN_AREA + 61, last - 2, PICTURES_EVERY)
            presses = sta_runs.presses(sta_runs.NEW_GAME + wandering(self.args.seed, area, last))
            def draw(kind, how, env):
                name = f"pictures_{area}_{kind}"
                self.play(name, last, ["--draw", how, "--frame-rate", "30", "--start-area", str(area),
                                       "--dump-frames", str(self.folder / name),
                                       "--dump-at", ",".join(map(str, moments)), *presses], env)
                return self.folder / name

            ps2 = draw("ps2", "ps2", SAME_PICTURE)
            for kind, (env, most) in PICTURE_KINDS.items():
                native = draw(kind, "native", env)
                for at in moments:
                    picture = f"frame_{at:06d}.png"
                    unlike = int((abs(blocks(native / picture) - blocks(ps2 / picture)).max(axis=2) > BLOCK_LEVELS).sum())
                    if unlike > most:
                        raise Failed(f"area {area}, seed {self.args.seed}, vblank {at}, {kind}: {unlike} blocks unlike "
                                     "the PS2's")
            return len(moments) * len(PICTURE_KINDS)
        return [partial(part, a) for a in self.areas((12, 61, 91), sta_runs.AREAS)], "pictures as the PS2's way"

    def wander(self):
        sanitized = Path(sta_runs.ROOT) / "out" / "linux-clang-asan" / "citadel"
        exe = self.args.exe if self.args.quick or not sanitized.exists() else str(sanitized)

        def part(area):
            name = f"wander_{area}"
            (self.folder / name).mkdir()
            counts = self.folder / name / "census.tsv"
            last = sta_runs.IN_AREA + WANDER_VBLANKS
            log_path = self.folder / f"{name}.log"
            try:
                sta_runs.run(exe, self.args.disc, last,
                             ["--renderer", "scene", "--draw", "native", "--start-area", str(area),
                              *wandering_picture(self.args.seed, area), *interruptions(self.args.seed, area, last),
                              *sta_runs.presses(sta_runs.NEW_GAME + wandering(self.args.seed, area, last))],
                             log_path=log_path,
                             env={"STA_DATA_DIR": str(self.folder / name), "STA_DRAW_CENSUS": str(counts),
                                  "STA_DRAW_CENSUS_FROM": str(sta_runs.IN_AREA), "ASAN_OPTIONS": "detect_leaks=0"})
            except SystemExit: # (the program failed: its log says of what)
                pass
            log = log_path.read_text(errors="replace")
            # (the game's own code reads its files' packed values where they lie, which these CPUs allow)
            faults = [line for line in re.findall(r".*runtime error: .*|.*ERROR: AddressSanitizer.*", log)
                      if not ("/decomp_src/" in line and "misaligned address" in line)]
            if f"stop: {last} vblanks run" not in log:
                faults.append("did not play to the end")
            else:
                row = native_census.read_counts(counts, log)
                if row["gs_bytes"] <= REBUILT_BYTES:
                    row["gs_bytes"] = 0
                faults += native_census.left_to_ps2(row)
            if faults:
                raise Failed(f"area {area}, seed {self.args.seed}: {'; '.join(faults[:3])}")
            return WANDER_VBLANKS

        def compared(area):
            """The same way again, each draw's material and texture compared with what the PS2's packets set"""
            last = sta_runs.IN_AREA + WANDER_VBLANKS
            log = self.play(f"wander_{area}_compared", last,
                            ["--draw", "native", "--start-area", str(area), *wandering_picture(self.args.seed, area),
                             *interruptions(self.args.seed, area, last),
                             *sta_runs.presses(sta_runs.NEW_GAME + wandering(self.args.seed, area, last))],
                            {"STA_MATERIAL_CHECK": "1", "STA_MODEL_TEXTURE_CHECK": "1"})
            checked_draws(area, log)
            return WANDER_VBLANKS
        return ([partial(way, a) for a in self.areas((10, 70, 91), sta_runs.AREAS) for way in (part, compared)],
                f"vblanks of wandering ({'the build given' if exe == self.args.exe else 'ASan and UBSan'}; compared)")

    def vulkan(self):
        def part():
            log = self.area("vulkan", 70, 5000, 5004, env={"VK_INSTANCE_LAYERS": "VK_LAYER_KHRONOS_validation",
                                                           "VK_KHRONOS_VALIDATION_VALIDATE_SYNC": "true",
                                                           "VK_LOADER_DEBUG": "layer"})
            if "VK_LAYER_KHRONOS_validation" not in log:
                raise Failed("the validation layer was not loaded")
            named = {n for n in re.findall(r"(?:VUID|SYNC)-[\w-]+", log) if n not in KNOWN_VALIDATION}
            if named:
                raise Failed(", ".join(sorted(named)[:4]))
            return 5002
        return [part], "vblanks with no message"


STAGES = ["shader", "coverage", "textures", "same_game", "geometry", "motion", "menus", "fog", "states", "repeat", "few_sets", "saves",
          "slow_gpu", "wander", "pictures", "vulkan"]


def checked_draws(area, log):
    """How many draws a run with the material and texture checks on compared, none of them unlike the PS2's"""
    rows = re.findall(r"(model|light map|particle|UI) materials: (\d+) native, (\d+) fallback, (\d+) mis", log)
    images = re.search(r"native textures: .* (\d+) fallback draws, (\d+) mismatches", log)
    if len(rows) != 4 or not images:
        raise Failed(f"area {area}: no counts in the log")
    # (while it checks, the 2D keeps its original uploads and counts them as fallback: only the world's fallbacks are
    # faults here, and the coverage and wander stages count the 2D's in normal play)
    wrong = [" ".join(r) for r in rows if int(r[3]) or (r[0] != "UI" and int(r[2]))]
    wrong += sorted(set(re.findall(r"material mismatch (.+?) v\d+", log)))
    ui_fallback = int(rows[3][2])
    if wrong or int(images[1]) > ui_fallback or int(images[2]):
        raise Failed(f"area {area}: {wrong or images[0]}")
    return sum(int(r[1]) for r in rows)


def blocks(path):
    """A picture averaged to 160 by 112"""
    with Image.open(path) as picture:
        return numpy.asarray(picture.convert("RGB").resize((160, 112), Image.Resampling.BOX), float)


def wandering_picture(seed, area):
    """The options a wander's picture is made with, the same for the same seed and area"""
    hand = random.Random(f"{seed}/{area}/picture")
    return [option for choices in WANDER_PICTURES for option in hand.choice(choices)]


def interruptions(seed, area, last):
    """What a player may do at any moment besides, the same for the same seed and area: a save and later its load, quick
    or exact, and another resolution twice"""
    hand = random.Random(f"{seed}/{area}/interruptions")
    kind = hand.choice(("quick", "state"))
    save, load = sorted(hand.sample(range(sta_runs.IN_AREA + 100, last - 200), 2))
    acts = [f"{kind}-save@{save}", f"{kind}-load@{max(load, save + 60)}"]
    acts += [f"scale{hand.randint(1, 3)}@{hand.randrange(sta_runs.IN_AREA + 50, last - 50)}" for _ in range(2)]
    return ["--debug-at", ",".join(acts)]


def wandering(seed, area, last):
    """A script of presses from the area's start on, the same for the same seed and area"""
    hand = random.Random(f"{seed}/{area}")
    script, at = [], sta_runs.IN_AREA + 10

    def tap(button, wait):
        nonlocal at
        script.append(f"{at}:{button}:4")
        at += wait

    while at < last:
        button = hand.choices(list(WANDER), WANDER.values())[0]
        if button == "start": # (the pause, and on again)
            tap(button, hand.randint(20, 60))
            tap(button, 20)
        elif button == "select":
            tap(button, 40)
            for _ in range(hand.randint(3, 12)):
                tap(hand.choices(list(MENUS), MENUS.values())[0], hand.randint(8, 30))
            for _ in range(5): # (out of the deepest)
                tap("cross", 25)
        else:
            held = hand.randint(3, 12) if hand.random() < 0.3 else hand.randint(20, 90)
            script.append(f"{at}:{button}:{held}")
            at += hand.randint(5, held + 5) # (often before the last is let go of)
    return script


def clear_pictures(folder, stage):
    for path in folder.glob(f"{stage}*/**/*.png"):
        path.unlink()


def run_part(part):
    """(what it found, None) or (None, why it failed)"""
    try:
        return part(), None
    except (Failed, SystemExit, OSError, subprocess.TimeoutExpired) as error:
        return None, str(error)[-300:].replace("\n", " ")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--exe")
    parser.add_argument("--disc")
    parser.add_argument("--stages", default=",".join(STAGES))
    parser.add_argument("--jobs", type=int, default=6, help="games at once (each: 250 MB, 100 MB of the GPU's)")
    parser.add_argument("--seed", type=int, default=1, help="of the wandering: another number, another way")
    parser.add_argument("--quick", action="store_true")
    args = parser.parse_args()
    if args.stages == "list":
        print("\n".join(STAGES))
        return 0
    stages = args.stages.split(",")
    unknown = [s for s in stages if s not in STAGES]
    if unknown or args.out is None:
        parser.error(f"no stage {unknown[0]}" if unknown else "--out is required")
    args.exe = str(Path(args.exe or sta_runs.find_exe()).resolve(strict=True))
    args.disc = str(Path(sta_runs.find_disc(args.disc)).resolve(strict=True))
    args.out = args.out.resolve()
    if args.out.exists() and any(args.out.iterdir()):
        parser.error(f"{args.out} is not empty")
    args.out.mkdir(parents=True, exist_ok=True)

    checks = Checks(args)
    lines = ["# The native renderer checked", "", "| Stage | Result | Found |", "|---|---|---|"]
    began = time.monotonic()
    all_passed = True
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        # (every stage's parts queued at once: the last long one does not hold the others up)
        queued = [(stage, what, [pool.submit(run_part, p) for p in parts])
                  for stage in stages for parts, what in [getattr(checks, stage)()]]
        for stage, what, parts in queued:
            results = [p.result() for p in parts]
            failures = [why for _, why in results if why is not None]
            found = "; ".join(failures) if failures else f"{sum(n for n, _ in results)} {what}"
            verdict = "FAIL" if failures else "pass"
            all_passed &= not failures
            if not failures:
                clear_pictures(args.out, stage)
            lines.append(f"| {stage} | {verdict} | {found} |")
            print(f"{verdict}  {stage:9} {found}", flush=True)
    lines += ["", f"{time.monotonic() - began:.0f} seconds, {args.jobs} at a time."]
    (args.out / "report.md").write_text("\n".join(lines) + "\n")
    return 0 if all_passed else 1


if __name__ == "__main__":
    sys.exit(main())
