/* The problem report (port/report/problem_report.cpp; docs/PROBLEM_REPORTS.md), as Holyland's: the developer menu's
   Report a Problem (the player menu's, when it comes) saves <data folder>/reports/citadel-report-<time>.zip and opens
   the repository's issue form in the browser, filled in, with the folder that holds the zip. GitHub cannot attach a
   file from a link, so the player drags the zip into the form. Nothing is sent by the game.

   The zip:
     README.txt        what is in it
     system.txt        the build, the system, the CPU, memory, displays, the window, sound, controllers, free disk
     game.txt          the run: where in the game, running time, vblanks, the options; and what could not be taken
     settings.json     the settings file as it is
     environment.txt   the command line and the variables that change the game, SDL or the GPU's driver
     logs/game.log     this run's log: its first lines (the build, the GPU) and its last (port/include/port/log_ring.h)
     screenshot.png    the last picture shown (with a window)
     saves/            the memory card's saves and the quick saves (not the exact states, *.stastate)
   Texts are redacted: the home folder, the user's and the computer's names and e-mail addresses are taken out.

   STA_REPORT_NO_OPEN=1: no browser or folder opened; the link goes to <zip>.url.txt (tests). --debug-at report@V starts
   one at vblank V. The game's thread, but for the zip, made on a thread of its own ("problem report"). */
#ifndef PORT_PROBLEM_REPORT_H
#define PORT_PROBLEM_REPORT_H

#include "port/quicksave.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Starts a report: what needs the game is taken now (and where the player stands at the next frame of play), the zip
   made on a thread of its own, the form opened at a vblank after (port_report_vblank). Nothing while one is made. */
void port_report_start(void);
/* What the last report did, for the menu: "" before the first */
const char *port_report_message(void);
/* Each vblank: a finished report's form and folder opened, and its notice shown */
void port_report_vblank(void);

/* The game's side (Quick_Frame), each frame of play with the player in control: 1 while a report waits for where the
   player stands, which port_report_place then gives */
int port_report_wants_place(void);
void port_report_place(const PortQuickInfo *now);

#ifdef __cplusplus
}
#endif

#endif
