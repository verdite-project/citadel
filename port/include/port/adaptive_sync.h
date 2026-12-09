/* Adaptive sync (VRR: FreeSync, G-Sync, HDMI VRR): the screen refreshes when a
   picture comes, at any rate in its range, instead of on its own clock, so any
   rate the game draws at is shown evenly and nothing tears. As Holyland's: with
   --adaptive-sync (port_options.adaptive_sync) the window waits for the screen
   as with --vsync, and the pictures a second stay under adaptive_sync_cap_hz of
   the screen's (port/platform/pacing.c's port_pacing_rate), over the top of the
   range the screen would hold pictures back a refresh each. Whether the screen
   and the system have VRR on is theirs to say (Linux: the compositor's
   setting); without it this is plain VSync.

   port/platform/adaptive_sync.c; no state. */
#ifndef PORT_ADAPTIVE_SYNC_H
#define PORT_ADAPTIVE_SYNC_H

#ifdef __cplusplus
extern "C" {
#endif

/* The most pictures a second that keep a VRR screen of refresh_hz in its range
   with room for the pictures' unevenness: refresh_hz less refresh_hz^2 / 3600,
   rounded down (59 at 60, 138 at 144, 161 at 170, 224 at 240). 0 when
   refresh_hz is not known (0 or less): no cap. */
int adaptive_sync_cap_hz(int refresh_hz);

#ifdef __cplusplus
}
#endif

#endif
