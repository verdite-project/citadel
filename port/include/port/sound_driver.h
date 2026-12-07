/* The stand-in for the game's IOP sound driver (port/audio/sound_driver.c): silent for now. */
#ifndef PORT_SOUND_DRIVER_H
#define PORT_SOUND_DRIVER_H

/* Registers the driver's RPC server (0x101A) with the IOP stand-in. */
void port_sound_driver_init(void);

#endif
