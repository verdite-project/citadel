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
  fog       no flash, and the same picture at the same moment at 60, 120 and 240 Hz
  states    a save state loaded while native draws are pending
  repeat    the same run twice gives the same pictures byte for byte
  few_sets  the pictures with descriptor pools of 5 sets, filled at once, the same as with the usual ones
  saves     the ending played to its save screen, saved to the card and loaded; and left without a save
  slow_gpu  on Mesa's software renderer, far too slow for it, the game at 60 Hz as fast as at 30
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
import re
import shutil
import subprocess
import sys
import time

import motion_compare
import sta_runs

TOOLS = Path(__file__).resolve().parent
PART_SECONDS = 600
# The PS2's filtering, fog and screen passes on both sides, so that what is left to differ is the geometry
# (docs/NATIVE_RECORDS.md, Visual review)
GEOMETRY_ONLY = {"STA_NATIVE_MATERIALS": "0", "STA_TEXTURE_UPLOAD_FALLBACK": "1", "STA_SCREEN_RECORD_FALLBACK": "1"}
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
            rows = re.findall(r"(model|light map|particle|UI) materials: (\d+) native, (\d+) fallback, (\d+) mis", log)
            images = re.search(r"native textures: .* (\d+) fallback draws, (\d+) mismatches", log)
            if len(rows) != 4 or not images:
                raise Failed(f"area {area}: no counts in the log")
            # (while it checks, the 2D keeps its original uploads and counts them as fallback: only the world's
            # fallbacks are faults here, and the coverage stage counts the 2D's in normal play)
            # and so does the 2D's edge: checking keeps the animated textures' packets, which leave the GS repeating
            # where the game-over screen's sprites (area 64) say clamp: only the texel past their edge differs
            reasons = set(re.findall(r"material mismatch (.+?) v\d+", log))
            wrong = [r for r in rows if (r[0] != "UI" and (int(r[2]) or int(r[3])))]
            wrong += sorted(reasons - {"wrap"})
            ui_fallback = int(rows[3][2])
            if wrong or int(images[1]) > ui_fallback or int(images[2]):
                raise Failed(f"area {area}: {wrong or images[0]}")
            return sum(int(r[1]) for r in rows)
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


STAGES = ["shader", "coverage", "textures", "same_game", "geometry", "fog", "states", "repeat", "few_sets", "saves",
          "slow_gpu", "vulkan"]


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
