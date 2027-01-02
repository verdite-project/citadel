/* The sound effects as the PC plays them (port/audio/se_player.c): what the game's IOP sound driver does with
   Sony's sequencer and synthesizer, done directly. Each channel (0 to 7) has a bank: its .hd and .sq files in IOP
   RAM and its .bd samples in the SPU's memory. A sound is a sequence of the channel's bank; it plays on a slot of the
   channel (0 to 31), whose bit the game reads back to see it end, and whose volume and pitch the game sets each
   frame. Mixed at 48 kHz on the game's clock, once a vblank, into the sound output's effects line (held a margin
   ahead of the device: port/include/port/audio_feed.h).

   Each note rises, holds and dies away by its timbre's envelope (port/include/port/envelope.h): a stopped sound
   gives its slot up at once and its notes ring out. What the timbres send to the area's room comes back as reverb
   (port/include/port/reverb.h).

   Not done: the timbres' other fields (their own volume, pan and tuning), and a sequence's volume events. Game thread
   only. */
#ifndef PORT_SE_PLAYER_H
#define PORT_SE_PLAYER_H

#include <stdint.h>

#include "port/reverb.h"

#define SE_PLAYER_CHANNELS 8
#define SE_PLAYER_SLOTS 32 /* per channel: a bit of the channel's status word */
#define SE_PLAYER_SPU_RAM_BYTES 0x200000u
#define SE_PLAYER_NO_SLOT 0xFF

/* sceSdVoiceTrans: copies IOP RAM to the SPU's memory. Returns the bytes moved (rounded up to 64, as libsd's DMA
   moves them), or 0 when the range leaves either memory. */
uint32_t se_player_load_samples(uint32_t iop_src, uint32_t spu_dst, uint32_t bytes);

/* A channel's bank: where its .bd samples start in the SPU's memory and its .hd file in IOP RAM (SET_CHANNEL), and its
   .sq file in IOP RAM (BIND_BANK). The files are read when a sound starts, so they may be loaded after. */
void se_player_set_samples(int channel, uint32_t bd_spu_addr, uint32_t hd_iop_addr);
void se_player_set_sequences(int channel, uint32_t sq_iop_addr);

/* Starts sequence `seq` of set `set` on the channel, repeating it until stopped when `repeat` is set. Returns the
   slot it plays on, or SE_PLAYER_NO_SLOT when it plays nothing (no such sound, or every slot busy). */
int se_player_start(int channel, uint32_t set, uint32_t seq, int repeat);
/* The slot is free at once; its sounding notes die away by their envelopes, at the volume and pitch they had. */
void se_player_stop(int channel, int slot);
void se_player_stop_channel(int channel);
void se_player_stop_all(void);

/* The slot's volume on each side (0 to 0x3FFF, full until the game sets it) and pitch (0x100: the sample's own
   rate). */
void se_player_set_voice(int channel, int slot, int volume_l, int volume_r, int pitch);
/* The slot's sound at a percentage of what it would be (0 to 100; 100 as it starts), whatever volume the game sets */
void se_player_set_percent(int channel, int slot, int percent);
/* The volume over all sound effects: 0 to 0x3FFF. */
void se_player_set_master_volume(int volume);
/* The volume of a channel's sounds: 0 to 0x7F. */
void se_player_set_channel_volume(int channel, int volume);

/* The room the sounds ring in from here on, and its level on each side (0 to 1); the last one's tail is cut. None until
   the game names one. */
void se_player_set_reverb(ReverbRoom room, float level_l, float level_r);

/* The channel's slots that are playing, a bit each. */
uint32_t se_player_playing(int channel);

/* Once a vblank: mixes one vblank of sound and queues it (and the menu's sounds: se_player_menu_mix). */
void se_player_vblank(void);

/* ---- The player menu's sounds (port/include/port/menu_sounds.h)
   ------------------------------------------------------ A sound of the game's banks played for the port's menu, on
   slots of its own (the game never sees them) mixed into AUDIO_LINE_MENU, which plays on while the menu holds the game.
   Not kept in save states, and not heard in the game's room. */
#define SE_PLAYER_MENU_SLOTS 4
/* Starts sequence `seq` of set `set` of the channel's bank at these volumes (0 to 0x3FFF a side); the oldest menu
   sound gives its slot up when all are busy. 1 when it plays. */
int se_player_start_menu(int channel, uint32_t set, uint32_t seq, int volume_l, int volume_r);
/* Mixes the menu's sounds and queues them, as much as tops their line up to its margin (70 ms) on the device's
   clock: from se_player_vblank in play, and from the window's loop while a menu holds the game (no vblanks then).
   With no output, a 60th of a second. */
void se_player_menu_mix(void);

struct PortStateIo;
/* (a save state, port/platform/savestate.c) */
void se_player_state(struct PortStateIo *io);
#endif
