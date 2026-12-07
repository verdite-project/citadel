/* The IOP's side as the PC port plays it (port/sdk/sif.c): its 2 MB of RAM, the heap the game allocates
   from with sceSifAllocIopHeap, and the RPC servers the game's IOP modules would run. A module the PC
   stands in for (the sound driver, later) registers its server here; a call to a server nobody
   registered returns zeros. */
#ifndef PORT_IOP_H
#define PORT_IOP_H

#include <stddef.h>
#include <stdint.h>

#define IOP_RAM_SIZE 0x200000u

/* The IOP's RAM: what the game's SIF DMA wrote, at its IOP addresses. */
uint8_t *port_iop_ram(void);

/* An RPC call's work on the IOP: fno is the call's function number, send the request (ssize bytes), recv
   the reply buffer (rsize bytes, zeroed before the call). Runs on the calling EE thread. */
typedef void (*IopRpcServer)(uint32_t fno, const void *send, int ssize, void *recv, int rsize);

/* Makes `server` answer the calls bound to sid (sceSifBindRpc's request). */
void port_iop_register(uint32_t sid, IopRpcServer server);

#endif
