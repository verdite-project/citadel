/* The PS2 C runtime's functions the port provides (port/sdk/libc_ps2.c). */
#ifndef PORT_LIBC_PS2_H
#define PORT_LIBC_PS2_H

void ps2_srand(unsigned int seed);
int ps2_rand(void);
/* newlib's mktime on the SDK's 9-int struct tm: normalises it, returns seconds since 1970 */
int ps2_mktime(int *fields);

#endif
