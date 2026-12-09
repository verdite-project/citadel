/* The build this is (Holyland's port/include/port/version.h): port_version is the release ("0.1.0", from
   STA_VERSION at configure), "" in a developer's build; port_build_rev is the source's `git describe --always
   --dirty` at build time (the release's "v0.1.0" in a source tree without git, else "unknown"). The log's first line
   says both, and whether the build is optimized. */
#ifndef PORT_VERSION_H
#define PORT_VERSION_H

#ifdef __cplusplus
extern "C" {
#endif

extern const char port_version[];
extern const char port_build_rev[];
/* 1 when the port's code was compiled with the compiler's optimizations (-O1 and up), 0 when not (a Debug build):
   such a build runs several times slower and stutters */
extern const int port_build_optimized;

#ifdef __cplusplus
}
#endif

#endif
