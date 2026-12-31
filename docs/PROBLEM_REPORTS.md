# Problem reports

Ported from Holyland's (`docs/port/PROBLEM_REPORTS.md` there, modelled on Soulbrandt's). **Make a Report** saves a
report file and opens the repository's issue form in the browser, filled in, with the folder that holds the report.
A link can fill in an issue's text but cannot attach a file, so the player drags the zip into the form, whose
"Report file (.zip)" box is required. The game sends nothing.

Where it is: the player menu (F1), **Report a Problem** > **Make a Report**; and the developer menu (Shift+F1),
Overlays tab, **Report a Problem**. `--debug-at report@V` makes one at vblank V.

Code: `port/include/port/problem_report.h`; `port/report/` (`problem_report.cpp` the game's flow, `system_facts.cpp`
the game's facts, and Holyland's parts as they are: `pc_facts.cpp` the PC, `report_bundle.cpp` the files on their way
into the zip, `report_text.cpp` redaction and the link, `zip_archive.cpp` the zip, deflated by libchdr's miniz). The
form: `.github/ISSUE_TEMPLATE/report.yml` (GitHub reads it from the default branch only).

## What happens

1. On the game's thread, when the row is chosen: the last picture shown is written as a PNG, and the system's, the
   run's and the environment's facts are taken. The game's side gives where the player stands at its next frame of
   play (`Quick_Frame`).
2. On a thread of its own ("problem report"): it waits up to a second for where the player stands, zips everything
   into `<data folder>/reports/citadel-report-<time>.zip`, and makes the form's link.
3. At the next vblank, on the game's thread: the form and the folder are opened (SDL_OpenURL), and a notice says
   where the zip is. In play a report takes a few hundredths of a second; out of play about a second.

## The form

The link fills in, by the boxes' ids (`report::issue_url`), **Where in the game** ("Area 10, at x, y, z. HP 628/628,
MP 596/596", or "Not in play") and **Details** (the zip's name, `system.txt` and the run's facts). The same texts go in
a plain issue's body too, for when the form is not on the default branch.

## What the zip holds

| File | What |
|---|---|
| `system.txt` | the build (version, commit, optimized or not, compiler), the system and session, CPU, memory (the PC's and the game's), the GPU and its driver (the renderer's `describe`), SDL, the video driver, each display, the window, sound, controllers, free disk space |
| `game.txt` | where in the game, running time, vblanks, the disc's file name, renderer, frame rate, VSync, game speed, the picture's options; and what the report could not take |
| `settings.json` | the settings file as it is |
| `environment.txt` | the command line and the variables that change the game, SDL, the Vulkan loader or a GPU driver (`STA_`, `SDL_`, `VK_`, `RADV_`, `MESA_`, ...) |
| `logs/game.log` | this run's log (below) |
| `screenshot.png` | the last picture shown, the game's (with a window) |
| `saves/`, `saves/quicksaves/` | the save slots, the memory card's saves of before and the quick saves of before (8 MB a file, 32 MB in all at most); not the exact states (`*.stastate`) |

**The log.** Citadel has no launcher to keep the game's output. With `STA_GAME_LOG=<file>` (the file the game's output
goes to) the report takes its first 300 lines and its last 3 MB. Without it, the port's own lines kept in memory
(`port/include/port/log_ring.h`: the first 64 and the last 1024); the renderers' own lines are not among them, and
`game.txt` says so.

## Privacy

Reports are posted on a public issue. Every text in the zip and the link goes through `report::redact`: the home
folder becomes `~`, the user's name `<user>` and the computer's name `<computer>` (a system's default name such as
Fedora's `fedora` is left), e-mail addresses `<e-mail>`. The saves hold the player's character; the row's help says so.

## Differences from Holyland

- No crash report: Holyland's comes from its launcher, which Citadel does not have.
- No quick save where the player stands (Holyland's `quick-now`): Citadel's quick saves go to slots only. The slots'
  quick saves are in the zip.
- No `game_state.json`: Citadel has no F10 dump. "Where in the game" comes from the quick save's own facts instead
  (the area number; STA's areas have no names in the port yet).
- The log: see above (Holyland's launcher keeps it).
- The menu: the developer menu's row until the player menu comes.

## Testing

- `STA_REPORT_NO_OPEN=1` opens nothing and writes the link to `<zip>.url.txt`.
- `report_test`: Holyland's: redaction, the link and its cutting, a log's start and end, a zip read back, a bundle's
  redaction and saves budget. `log_ring_test`: the first lines kept.
- Measured (2026-12-09): headless in play, `--debug-at report@6000`: Where "Area 10, at -1906, -1190, 4863. HP
  628/628, MP 596/596", made in 0.0 s, the link 3.4 KB; in a window, with the screenshot (640 x 448) and the displays,
  the window, sound and the controller in `system.txt`; the user's name and home folder nowhere in the zip or link.
