/* The last lines port_log wrote (port/platform/log_ring.c), kept for the developer menu's Log tab. A line longer than
   LOG_RING_LINE_BYTES - 1 bytes is cut; once LOG_RING_LINES are kept, each new line drops the oldest. Game's thread
   only (port_log is called on it alone). */
#ifndef PORT_LOG_RING_H
#define PORT_LOG_RING_H

#include <stddef.h>
#include <stdint.h>

#define LOG_RING_LINES 1024
#define LOG_RING_LINE_BYTES 240

/* Keeps a copy of line (without a final newline, if it has one). */
void log_ring_add(const char *line);
/* The lines kept: at most LOG_RING_LINES. */
size_t log_ring_count(void);
/* The kept line at index (0 the oldest kept), or NULL past the end. Valid until the next log_ring_add or clear. */
const char *log_ring_line(size_t index);
/* Every line ever added, kept or dropped (a reader tells new lines by it). */
uint64_t log_ring_total(void);
/* The first LOG_RING_FIRST_LINES lines ever added are kept apart too (the build, the GPU, the options: a problem
   report's log starts with them): how many, and each (NULL past the end) */
#define LOG_RING_FIRST_LINES 64
size_t log_ring_first_count(void);
const char *log_ring_first_line(size_t index);
/* Forgets the kept lines (the total and the first lines stay). */
void log_ring_clear(void);

#endif
