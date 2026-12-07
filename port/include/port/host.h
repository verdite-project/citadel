/* The PC port's view of the PlayStation 2: the types and macros the game code uses where it relied on
   the EE (32-bit addresses, game RAM, the scratchpad, the hardware registers). The patched common.h
   includes this. From Holyland (port/include/port/host.h), whose design Citadel follows.

   sptr and uptr (pointer-sized integers) come from the decomp's types.h. */
#ifndef PORT_HOST_H
#define PORT_HOST_H

#include <stddef.h>
#include <stdint.h>

/* ---- Game RAM and EE addresses --------------------------------------------------------------
   One block standing in for the EE's 32 MB of RAM (plus room for host growth). Its offsets are EE
   addresses. Everything the game
   loads from disc lives in it, so a 32-bit word in a file can hold an address in it. The game's
   globals (in the program's image, not in game RAM) get EE addresses from 0x40000000 up
   (port/platform/ee_address.c), so a 32-bit word can point at them as well; the scratchpad keeps its
   PS2 address, 0x70000000. Only the stack and the C heap have no EE address. */
#define EE_RAM_SIZE 0x4000000u /* 64 MB: the PS2's 32 MB, and as much again for host growth */
extern unsigned char *ee_ram;

/* An EE address, kept in 32 bits: the field type of an "overlay" or "save" struct (one
   whose layout is fixed because it is read from disc or written to a save) where the PS2 kept a
   pointer. 0 is NULL. Write the pointed-to type in a comment: EEWord parts; (ModelPart *) */
typedef uint32_t EEWord;

/* The pointer an EEWord holds, as type T (a pointer type): EE_PTR(ModelPart *, header->parts). */
#define EE_PTR(T, word) ((T)ee_ptr_of((EEWord)(word)))
/* The EEWord for a pointer into game RAM or the game's globals (traps for any other pointer). */
#define EE_WORD(ptr) ee_word_of((const void *)(ptr), __FILE__, __LINE__)
/* A pointer at a fixed EE address in game RAM: EE_RAM_AT(char *, 0x209700). */
#define EE_RAM_AT(T, ee_address) ((T)(ee_ram + (uint32_t)(ee_address)))

void *ee_static_ptr_of(EEWord word);
/* Gives host memory the game may hand to DMA a window of EE addresses (after port_address_init). */
void ee_address_add_window(const void *start, size_t size);
/* The same, NULL for an address the PC never handed out (one from outside, as a mod's) */
void *ee_static_ptr_try(EEWord word);
static inline void *ee_ptr_of(EEWord word) {
    if (word == 0) {
        return (void *)0;
    }
    return word < EE_RAM_SIZE ? (void *)(ee_ram + word) : ee_static_ptr_of(word);
}
/* How many bytes from an EE address to the end of the memory it is in (game RAM, the scratchpad, a window); 0 for an
   address the PC never handed out. For checking a range the game names before reading it. */
size_t ee_bytes_from(EEWord word);
EEWord ee_word_of(const void *ptr, const char *file, int line);
/* The same, without the trap: 1 and the EEWord, or 0 for a pointer with none (the stack, the heap). */
int ee_word_try(const void *ptr, EEWord *word);

/* ---- The scratchpad -------------------------------------------------------------------------
   The EE's 16 KB of fast RAM at 0x70000000. SPR(T, offset) is a pointer into it:
   ((f32 *)0x70000000) becomes SPR(f32 *, 0). */
extern unsigned char ee_scratchpad[0x4000];
/* its EE address, which EE_WORD gives and EE_PTR takes, as on the PS2 */
#define EE_SCRATCHPAD_ADDRESS 0x70000000u
#define SPR(T, offset) ((T)(ee_scratchpad + (offset)))

/* ---- Hardware registers ---------------------------------------------------------------------
   The EE's I/O registers (0x10000000..0x1000FFFF), the VU memories (0x11000000..0x1100FFFF) and the
   GS privileged registers (0x12000000..0x12001FFF) are plain memory on the PC: writes are kept,
   nothing reacts, and the host sets the few values the game waits on. EE_HW(T, address) is the
   register as a pointer: *(volatile int *)0x10003020 becomes *EE_HW(volatile int *, 0x10003020).
   The named registers are in eeregs.h. */
#define EE_HW(T, ee_address) ((T)ee_hw_ptr((uint32_t)(ee_address)))
void *ee_hw_ptr(uint32_t ee_address);

/* ---- Address spaces the PC does not have ----------------------------------------------------
   The EE reaches RAM uncached through 0x20000000|address and uncached-accelerated through
   0x30000000|address. On the PC both are the address itself. Use these instead of or-ing the bits
   into a pointer; PHYS() undoes them. */
#define UNCACHED(p) (p)
#define UNCACHED_ACCEL(p) (p)
#define PHYS(p) (p)

/* ---- VU0 macro mode -------------------------------------------------------------------------
   Inline asm that used VU0's registers is C on the PC. Where the game keeps values in VU0
   registers between calls, they live here, so the converted code reads and writes the same
   "registers" in the same order. */
typedef struct {
    float vf[32][4] __attribute__((aligned(16))); /* vf0 is (0, 0, 0, 1) */
    int32_t vi[16];
    float acc[4]; /* ACC */
    float q;      /* Q, the result of div/sqrt/rsqrt */
    float i;      /* I */
} EeVu0;
extern EeVu0 ee_vu0;

/* ---- Not done yet ---------------------------------------------------------------------------
   PORT_TODO("...") logs once (with the place) that a PS2-only path was reached on the PC. Stubs
   and converted code use it where a later step has to fill something in. */
void port_todo(const char *what, const char *file, int line);
#define PORT_TODO(what)                                                                            \
    do {                                                                                           \
        static int port_todo_seen_;                                                                \
        if (!port_todo_seen_) {                                                                    \
            port_todo_seen_ = 1;                                                                   \
            port_todo((what), __FILE__, __LINE__);                                                 \
        }                                                                                          \
    } while (0)

/* ---- Waiting on an interrupt handler ---------------------------------------------------------
   PORT_SPIN() is the body of a loop that waits, with no kernel call, for memory an interrupt handler
   changes. On the EE the interrupt comes while the loop spins; on the PC handlers run only in kernel
   calls (port/platform/kernel.c), so this lets EE time pass and runs the handlers that come due. No
   other thread of the same priority runs, as on the EE. */
void port_spin(void);
#define PORT_SPIN() port_spin()

/* Stops the game with a message: for states the PC port cannot go on from. */
void port_fatal(const char *file, int line, const char *fmt, ...) __attribute__((noreturn, format(printf, 3, 4)));
#define PORT_FATAL(...) port_fatal(__FILE__, __LINE__, __VA_ARGS__)

/* Sets up game RAM and gives the program's sections their EE addresses: before any game code runs. */
void port_memory_init(void);
void port_address_init(void);

#endif
