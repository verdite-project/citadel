/* The SIF (the EE's link to the IOP) and the IOP heap for the PC port (sdk/sifrpc.h, sdk/sifdev.h,
   port/include/port/iop.h). There is no IOP: an RPC call runs its server (registered by the port) on
   the calling thread and is done when it returns, a SIF DMA is a copy into the IOP's RAM, done at once,
   and the IOP's reboot and module loads do nothing. */
#include <string.h>

#include "port/host.h"
#include "port/iop.h"
#include "port/platform.h"
#include "port/savestate.h"
#include "sdk/eekernel.h"
#include "sdk/sifdev.h"
#include "sdk/sifrpc.h"

#define MAX_SERVERS 16
#define MAX_IOP_BLOCKS 128
/* the IOP heap: above the IOP kernel and modules, to the RAM's end */
#define IOP_HEAP_START 0x00100000u

static uint8_t iop_ram[IOP_RAM_SIZE] __attribute__((aligned(64)));

static struct {
    uint32_t sid;
    IopRpcServer server;
} servers[MAX_SERVERS];
static int server_count;

typedef struct {
    uint32_t start;
    uint32_t size;
} IopBlock;
static IopBlock iop_blocks[MAX_IOP_BLOCKS]; /* in use, by address */
static int iop_block_count;
static unsigned int dma_serial;

uint8_t *port_iop_ram(void) {
    return iop_ram;
}

void port_iop_register(uint32_t sid, IopRpcServer server) {
    if (server_count == MAX_SERVERS) {
        PORT_FATAL("too many IOP servers");
    }
    servers[server_count].sid = sid;
    servers[server_count].server = server;
    server_count++;
}

/* ---- RPC ------------------------------------------------------------------------------------------- */
void sceSifInitRpc(int mode) {
    (void)mode;
}

/* the client is bound at once; `serve` is nonzero, which the game waits for */
int sceSifBindRpc(sceSifRpcClientData *cd, unsigned int request, int mode) {
    (void)mode;
    cd->command = request;
    cd->serve = request;
    return 0;
}

int sceSifCallRpc(sceSifRpcClientData *cd, unsigned int rpc_number, unsigned int mode, void *sendbuf, int ssize,
        void *recvbuf, int rsize, sceSifEndFunc end_func, void *end_param) {
    /* the request, copied: the game often sends and receives in one buffer */
    static uint8_t request[0x10000];
    int i;

    (void)mode;
    if (ssize < 0 || (size_t)ssize > sizeof(request)) {
        PORT_FATAL("an RPC request of %d bytes", ssize);
    }
    if (sendbuf != NULL && ssize > 0) {
        memcpy(request, sendbuf, (size_t)ssize);
    }
    if (recvbuf != NULL && rsize > 0) {
        memset(recvbuf, 0, (size_t)rsize);
    }
    for (i = 0; i < server_count; i++) {
        if (servers[i].sid == cd->command) {
            servers[i].server(rpc_number, request, ssize, recvbuf, rsize);
            break;
        }
    }
    if (i == server_count) {
        PORT_TODO("an RPC to an IOP module the PC does not stand in for (it answers zeros)");
    }
    if (end_func != NULL) {
        end_func(end_param);
    }
    return 0;
}

/* every call is done when sceSifCallRpc returns */
int sceSifCheckStatRpc(sceSifRpcClientData *cd) {
    (void)cd;
    return 0;
}

/* The EE's own RPC server (the sound driver's, for the IOP's calls back): nothing on the PC calls it yet,
   so its thread sleeps for good. */
void sceSifSetRpcQueue(sceSifQueueData *qd, int key) {
    memset(qd, 0, sizeof(*qd));
    qd->key = key;
}

void sceSifRegisterRpc(sceSifServeData *sd, unsigned int request, sceSifRpcFunc func, void *buff,
        sceSifRpcFunc cfunc, void *cbuff, sceSifQueueData *qd) {
    sd->command = request;
    sd->func = func;
    sd->buff = buff;
    sd->cfunc = cfunc;
    sd->cbuff = cbuff;
    sd->base = qd;
    qd->link = sd;
}

sceSifServeData *sceSifRemoveRpc(sceSifServeData *sd, sceSifQueueData *qd) {
    if (qd->link == sd) {
        qd->link = NULL;
    }
    return sd;
}

sceSifQueueData *sceSifRemoveRpcQueue(sceSifQueueData *qd) {
    return qd;
}

void sceSifRpcLoop(sceSifQueueData *qd) {
    (void)qd;
    for (;;) {
        SleepThread();
    }
}

/* ---- SIF DMA: a copy into the IOP's RAM ------------------------------------------------------------- */
unsigned int sceSifSetDma(sceSifDmaData *sdd, int len) {
    int i;

    for (i = 0; i < len; i++) {
        if (sdd[i].size < 0 || sdd[i].dest > IOP_RAM_SIZE || (uint32_t)sdd[i].size > IOP_RAM_SIZE - sdd[i].dest) {
            PORT_FATAL("SIF DMA of %d bytes to IOP %#x, past the IOP's RAM", sdd[i].size, sdd[i].dest);
        }
        memcpy(iop_ram + sdd[i].dest, (const void *)sdd[i].src, (size_t)sdd[i].size);
    }
    return ++dma_serial;
}

/* negative: the transfer is done (they all are) */
int sceSifDmaStat(unsigned int id) {
    (void)id;
    return -1;
}

/* ---- The IOP's heap: first fit over the blocks in use --------------------------------------------- */
int sceSifInitIopHeap(void) {
    iop_block_count = 0;
    return 0;
}

int sceSifAllocIopHeap(int size) {
    uint32_t want = ((uint32_t)size + 63u) & ~63u;
    int i;

    if (size <= 0 || iop_block_count == MAX_IOP_BLOCKS) {
        return 0;
    }
    for (i = 0; i <= iop_block_count; i++) {
        uint32_t start = i == 0 ? IOP_HEAP_START : iop_blocks[i - 1].start + iop_blocks[i - 1].size;
        uint32_t end = i < iop_block_count ? iop_blocks[i].start : IOP_RAM_SIZE;

        if (end - start >= want) {
            memmove(&iop_blocks[i + 1], &iop_blocks[i], (size_t)(iop_block_count - i) * sizeof(IopBlock));
            iop_blocks[i].start = start;
            iop_blocks[i].size = want;
            iop_block_count++;
            return (int)start;
        }
    }
    return 0;
}

int sceSifFreeIopHeap(int addr) {
    int i;

    for (i = 0; i < iop_block_count; i++) {
        if (iop_blocks[i].start == (uint32_t)addr) {
            memmove(&iop_blocks[i], &iop_blocks[i + 1], (size_t)(iop_block_count - i - 1) * sizeof(IopBlock));
            iop_block_count--;
            return 0;
        }
    }
    return -1;
}

int sceSifFreeSysMemory(int addr) {
    return sceSifFreeIopHeap(addr);
}

/* ---- The IOP's reboot and its modules: nothing to do ------------------------------------------------ */
int sceSifRebootIop(const char *img) {
    (void)img;
    return 1;
}

int sceSifSyncIop(void) {
    return 1;
}

int sceSifLoadFileReset(void) {
    return 0;
}

void sceSifLoadModuleBuffer(void *addr, int args, int argp) {
    (void)addr;
    (void)args;
    (void)argp;
}

int sceFsReset(void) {
    return 0;
}

/* (a save state) the IOP's memory, its RPC servers and its heap */
void port_sif_state(PortStateIo *io) {
    PORT_STATE(io, iop_ram);
    PORT_STATE(io, servers);
    PORT_STATE(io, server_count);
    PORT_STATE(io, iop_blocks);
    PORT_STATE(io, iop_block_count);
    PORT_STATE(io, dma_serial);
}
