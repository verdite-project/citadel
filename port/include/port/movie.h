/* The movies (port/movie/movie_player.c): a PSS file on the disc played on the PC in place of the game's IPU
   player (core/movie.c's Movie_PlayFile). The picture goes to the GS's frame buffer at 0, as wide as the movie,
   which the game's display shows; the sound to the sound output. Game thread only. */
#ifndef PORT_MOVIE_H
#define PORT_MOVIE_H

typedef enum { PORT_MOVIE_ENDED, PORT_MOVIE_CANCELLED, PORT_MOVIE_FAILED } PortMovieResult;

/* Plays the file the game names ("cdrom0:\\TARGET\\OPENING.PSS;1") to its end, or until cancel() says so; it
   checks once a picture. volume: the SPU's, 0 to 0x3FFF. It says why when it fails. */
PortMovieResult port_movie_play(const char *path, int (*cancel)(void), int volume);

/* 1 while a movie plays */
int port_movie_playing(void);
/* (a state is about to replace the game: port/platform/savestate.c) Ends the movie playing, if any: its decoder,
   its buffers and its sound are let go. port_movie_play does not return: the thread it ran on is the state's. */
void port_movie_let_go(void);

#endif
