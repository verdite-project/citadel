# Citadel

Citadel is a native PC port (Windows and Linux, 64-bit) of *Shadow Tower Abyss* (FromSoftware, 2003),
built from the [sta-decomp](https://github.com/Voicedrew11/sta-decomp) decompilation of the PlayStation 2 game.
It follows the design of [Holyland](https://github.com/Voicedrew11/holyland), the King's Field IV port.

**Status:** early work in progress. Not playable yet.

Running the port requires your own disc image of the game.

## Game language

Citadel includes the English translation by **Mord of Swoonlight**, used with permission.
Use your original Japanese disc image for both languages. In first-time setup open **Display and Language**,
or press **F1** and choose **Gameplay > Game Language** while playing. The choice is saved automatically.
You can also pass `--language en` or `--language ja` for one run. Japanese is the default.

The English option covers game text and the opening and prologue subtitles. The movies and Japanese text
come from the disc. A disc with the 0.3 translation patch already applied stays in English.

## Where your files are

Settings (`settings.json`), the memory card (`saves/mc0`) and captures (`captures/`) live in the data folder:
`~/.local/share/citadel` on Linux (`$XDG_DATA_HOME/citadel` when that is set), `%APPDATA%\citadel` on Windows.
`STA_DATA_DIR=<folder>` uses another one for a run; `--saves` and `--captures` still override their folders. The
first start that makes the data folder copies `settings.json` and `saves/` from the working folder, where Citadel kept
them before, into it (nothing is moved or removed). The log's first line names the build (`git describe`, and the
release's version in a release build) and the data folder.

## Save states and quick saves

**F5** saves the whole running game to `states/slot0.stastate` in the data folder, **F7** loads it
([docs/SAVE_STATES.md](docs/SAVE_STATES.md)). A state loads only in the build that saved it.

**F2** quick-saves the game's progress anywhere in play, in the game's own save format, and **F4** loads it from
anywhere, movies and the game over screen included. Quick saves load in every build. They are kept together with the save
points' saves in save slots, one for each playthrough ([docs/QUICK_SAVES.md](docs/QUICK_SAVES.md)): the newest three quick
saves, and as many saves at save points as you like. Saves from earlier versions are copied into slot 1.

## Difficulty

**F1 > Gameplay > Difficulty**: Original, or Citadel, harder and fair with a mouse or a modern controller
([docs/DIFFICULTY.md](docs/DIFFICULTY.md)).

Cheats are in the F1 menu's Cheats tab ([docs/CHEATS.md](docs/CHEATS.md)).
