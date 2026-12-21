"""Run the F1 language switch on an original Japanese disc without taking window focus.

python tools/language_switch_test.py --disc PATH
Uses the SDL build and its Vulkan renderer. No translated image is needed.
"""
import argparse
from pathlib import Path
import tempfile

import sta_runs
from motion_compare import cases

# Open the player menu on Gameplay, switch while looking at an item, and switch
# back while looking at the databook. These are picture numbers, not wall time.
MENU = ["menu@5750"] + [f"menu-next@{5755 + 7 * i}" for i in range(6)]
MENU += ["menu-confirm@6070", "menu@6110", "menu@6980", "menu-confirm@7040", "menu@7090"]
FRAMES = [5740, 5910, 6110, 6250, 6390, 6630, 6790, 6950, 7060, 7220, 7370, 7540, 7670, 7820, 7990, 8210]
PRESSES = cases()["menu_10"][1] + [
    "5820:circle:6", "6040:down:6", "6150:down:6", "6300:cross:6", "6450:down:6", "6550:down:6",
    "6700:circle:6", "6870:circle:6", "6990:down:6", "7140:cross:6", "7290:right:6", "7440:circle:6",
    "7600:down:6", "7730:cross:6", "7910:right:6", "8100:circle:6",
]


def run(args, path, language, switch=False):
    path.mkdir()
    options = ["--renderer", "scene", "--draw", "native", "--render-size", "1280x720", "--frame-rate", "30",
               "--language", language, "--dump-frames", str(path), "--dump-at", ",".join(map(str, FRAMES))]
    if switch:
        options += ["--debug-at", ",".join(MENU)]
    log = sta_runs.run(args.exe, args.disc, FRAMES[-1] + 6, options + sta_runs.presses(PRESSES),
                       headless=not switch, env={"STA_DATA_DIR": str(path), "STA_HIDDEN_WINDOW": "1"})
    if "English patch detected" in log:
        raise SystemExit("Use an unpatched Japanese image to test both languages.")
    return {n: (path / f"frame_{n:06d}.png").read_bytes() for n in FRAMES}


def dialogue(args, root):
    # Slot 9 is saved while the ferryman is speaking. The selected language on load
    # must win over the one used to save, including the line already on screen.
    script = sta_runs.NEW_GAME + ["5130:circle", "5210:circle", "5450:circle"]
    start = ["--start-area", "22", "--place", "4880:2285,-300,-16380,0"] + sta_runs.presses(script)
    options = ["--renderer", "scene", "--draw", "native", "--frame-rate", "60", "--dump-at", "5598"]

    def frame(name, lang, extra):
        path = root / name
        path.mkdir()
        log = sta_runs.run(args.exe, args.disc, 5604, options + ["--language", lang, "--dump-frames", str(path)] + extra,
                           env={"STA_DATA_DIR": str(root)})
        if "--state-load" in extra and "State loaded from slot 9" not in log:
            raise SystemExit("Failed to load the ferryman state.")
        return (path / "frame_005598.png").read_bytes()

    english = frame("english", "en", start + ["--state-save-at", "5590:9"])
    japanese = frame("japanese", "ja", start)
    if english == japanese:
        raise SystemExit("Missing ferryman dialogue.")
    for lang, expected in [("ja", japanese), ("en", english)]:
        if frame("reload-" + lang, lang, ["--state-load", "9"]) != expected:
            raise SystemExit(f"Wrong dialogue when restoring the English state in {lang}.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--disc")
    parser.add_argument("--exe")
    args = parser.parse_args()
    args.exe = str(Path(args.exe or sta_runs.find_exe()).resolve())
    args.disc = sta_runs.find_disc(args.disc)
    with tempfile.TemporaryDirectory(prefix="citadel-language-") as temp:
        root = Path(temp)
        ja = run(args, root / "ja", "ja")
        en = run(args, root / "en", "en")
        switched = run(args, root / "switch", "ja", switch=True)
        for n in FRAMES:
            expected = en if 6070 < n < 7040 else ja
            if ja[n] == en[n]:
                raise SystemExit(f"No visible language difference at {n}. Check the menu script.")
            if switched[n] != expected[n]:
                raise SystemExit(f"Wrong picture after switching at {n}.")
        dialogue(args, root)
    print(f"Matched {len(FRAMES)} menu pictures through both changes and restored dialogue in both languages.")


if __name__ == "__main__":
    main()
