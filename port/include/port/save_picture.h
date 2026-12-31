/* The saves' pictures (port/platform/save_picture.c): what the player saw as the save was made, small, in a file
   beside it (.stathumb). A picture is asked for and comes with one of the next vblanks (port/platform/gs.c). */
#ifndef PORT_SAVE_PICTURE_H
#define PORT_SAVE_PICTURE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The most it is across and down: a wide picture fills one, a 4:3 one the other */
#define PORT_SAVE_PICTURE_WIDTH 256
#define PORT_SAVE_PICTURE_HEIGHT 144

typedef struct {
    int width, height; /* 0: none. Its pixels are square. */
    uint8_t rgb[PORT_SAVE_PICTURE_WIDTH * PORT_SAVE_PICTURE_HEIGHT * 3];
} PortSavePicture;

/* The next picture into the file `path`, or NULL: kept for port_save_picture_write (the save screen covers the game
   before the player has chosen where to save) */
void port_save_picture_ask(const char *path);
/* The picture kept, into `path`; none kept: no file */
void port_save_picture_write(const char *path);
/* None is kept or waited for: another game was loaded */
void port_save_picture_forget(void);
/* 1 when the file has a whole one */
int port_save_picture_read(const char *path, PortSavePicture *picture);

/* (port/platform/gs.c, each vblank) whether one is waited for, and the vblank's pixels */
int port_save_picture_wanted(void);
void port_save_picture_take(const uint32_t *rgba, int width, int height);
/* `width` by `height` RGBA (R in the low byte), shown `across` by `down`, made small; one that is all black is none */
void port_save_picture_shrink(PortSavePicture *out, const uint32_t *rgba, int width, int height, int across, int down);

#ifdef __cplusplus
}
#endif

#endif
