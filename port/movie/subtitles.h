/* Caption the original cutscene at its displayed picture number, before either upload path. */
#ifndef CITADEL_SUBTITLES_H
#define CITADEL_SUBTITLES_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MovieSubtitles MovieSubtitles;
MovieSubtitles *movie_subtitles_open(const char *path);
void movie_subtitles_draw(MovieSubtitles *subtitles, unsigned picture, uint8_t *rgba, int width, int height);
void movie_subtitles_close(MovieSubtitles *subtitles);

#ifdef __cplusplus
}
#endif

#endif
