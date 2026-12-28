/* settings.json on the disk: read, a broken one set aside, and written whole (port/platform/settings_file.c; the rules
   are Holyland's, port/overlay/settings.c there). What the text means is settings_json.c's. The game's thread only. */
#ifndef PORT_SETTINGS_FILE_H
#define PORT_SETTINGS_FILE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PORT_SETTINGS_FILE_NONE,   /* no settings of the player's: no file, an empty one, or a broken one now set aside */
    PORT_SETTINGS_FILE_READ,   /* `text` is an object of JSON */
    PORT_SETTINGS_FILE_LOCKED, /* there, but not read whole, or broken and not to be moved: never written over */
} PortSettingsFileState;

typedef struct {
    PortSettingsFileState state;
    char *text; /* with READ, the caller's to free; else NULL */
} PortSettingsFile;

/* Reads the file at `path`. One that is not an object of JSON is moved to "<path>.bad", in place of an older one, so
   the player's text is kept and settings are saved again. */
PortSettingsFile port_settings_file_read(const char *path);

/* `text` written beside `path`, then put in its place in one step. Returns 1, or 0 with the old file as it was. */
int port_settings_file_write(const char *path, const char *text);

#ifdef __cplusplus
}
#endif

#endif
