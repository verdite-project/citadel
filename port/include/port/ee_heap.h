/* The game's C heap (malloc, memalign, free) in game RAM, where the PS2's newlib heap was: from the end
   of the program image to the main thread's stack. The game's DMA tags hold heap addresses in 32 bits
   (EE_WORD), so its heap must be EE memory, not the host's.

   The game makes a handful of allocations (the IRX packs, Iop_Reboot's probe, the big game heap
   Mem_Init cuts its regions from, the BGM DMA buffer), so this is a first-fit list of blocks, not a
   general allocator. port/include/port/game_names.h points the game's calls here. */
#ifndef PORT_EE_HEAP_H
#define PORT_EE_HEAP_H

#include <stddef.h>
#include <stdint.h>

/* The heap's bounds as EE addresses: retail's _end (0x4BE180, aligned up) to the stack top (_stack). */
#define EE_HEAP_START 0x004BE200u
#define EE_HEAP_END 0x01F00000u

/* Forgets every block: the whole range is free again. port_memory_init calls it once game RAM exists;
   the tests call it between cases. */
void ee_heap_reset(void);

/* Allocates `size` bytes aligned to `align` (a power of two; 8 at least). NULL when nothing fits. */
void *ee_memalign(size_t align, size_t size);
void *ee_malloc(size_t size);
/* Frees a block ee_malloc or ee_memalign gave; NULL does nothing. Anything else is fatal. */
void ee_free(void *block);

/* Bytes still free in the largest free run (for the tests and logs). */
size_t ee_heap_largest_free(void);

#endif
