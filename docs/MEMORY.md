# How memory management works (phase 1, part 2)

This page explains the memory code in `src/mem.c`. Read [HOWWORK.md](../HOWWORK.md) and [PHASE1.md](PHASE1.md) first.

Memory management has three layers, each built on the one before:

1. the **physical memory manager** knows which pieces of RAM are free
2. **paging** gives the kernel a virtual address space and lets it map pages where it wants them
3. the **heap** (`kmalloc` and `kfree`) hands out small pieces of memory of any size

## 1. Finding out how much RAM there is

The kernel can't just assume a number. GRUB (and QEMU) pass a **memory map**: a list of ranges, each marked as usable RAM or reserved (for the BIOS, video memory, hardware and so on). We asked for it with the `MEMINFO` flag in the Multiboot header in `boot.s`. `pmm_init` walks the list and only trusts ranges of type 1 (usable).

Each entry holds a 64-bit base address and a 64-bit length. We only manage the first 1 GiB, so entries above 4 GiB are skipped and the rest are clamped. That keeps the code to 32-bit math.

## 2. The physical memory manager (PMM)

Physical memory is split into **frames** of 4 KiB each. The PMM keeps a **bitmap**: one bit per frame, 1 for used and 0 for free. For 1 GiB that is 262,144 bits, or 32 KiB.

`pmm_init` works in this order:

1. mark every frame as used
2. for each usable range from the memory map, mark its frames as free
3. mark these as used again, because they must never be handed out:
   - the first MiB (BIOS data, video memory and other old PC things)
   - the kernel itself, from `kernel_start` to `kernel_end`. Those are symbols from the linker script
   - the bootloader's information structure and the memory map

Marking everything used first and then freeing known-good ranges is the safe order: anything we don't understand stays off limits.

`pmm_alloc_frame` scans the bitmap for a zero bit, sets it and returns the frame's address. `pmm_free_frame` clears the bit. It refuses to free the first MiB, so a bug can't release the BIOS area. Frame 0 is never handed out, so the function can return `0` to mean "out of memory".

## 3. Paging

With paging on, every address a program uses is a **virtual address**. The CPU translates it to a **physical address** using tables the kernel provides. Why bother?

- different programs can get different views of memory, so one can't touch another (phase 2)
- the kernel can place memory wherever it likes in the address space
- unmapped addresses cause an error instead of reading garbage. Null pointer bugs become visible

The translation uses two levels. A 32-bit address is split into three parts:

```
 31          22 21          12 11           0
+--------------+--------------+--------------+
|  directory   |    table     |    offset    |
|   (10 bits)  |   (10 bits)  |   (12 bits)  |
+--------------+--------------+--------------+
```

- the **page directory** has 1024 entries. The top 10 bits of the address choose one. Each entry points to a page table
- a **page table** has 1024 entries. The next 10 bits choose one. Each entry points to a frame
- the last 12 bits are the position inside that 4 KiB frame

Each entry holds the physical address of the thing it points to, plus flag bits in the low 12 bits. We use two: **present** (bit 0) and **writable** (bit 1).

`paging_map(virt, phys, flags)` does this: find the directory entry, create a page table from a fresh frame if there isn't one, then fill in the table entry. After changing a mapping on a live system we run `invlpg`, because the CPU caches translations in the **TLB** and would otherwise keep using the old one.

### Identity mapping

`paging_init` maps every address to itself (virtual address = physical address) for all of RAM. That is an **identity map**. It matters because the moment paging turns on, the kernel's own code, stack and tables must still be reachable at the same addresses. Otherwise the very next instruction would fault.

Page 0 (the first 4 KiB) is deliberately left unmapped. A null pointer then points at nothing, so using it triggers a **page fault**. Try the `pagefault` command.

### Turning it on

Two registers do it:

- `CR3` gets the physical address of the page directory
- bit 31 of `CR0` (the PG bit) switches paging on

### Page faults

When the CPU can't translate an address, it raises exception 14 and puts the faulting address in `CR2`. The panic screen now reads `CR2` and decodes the error code: was the page missing or protected, was it a read or a write, kernel mode or user mode.

## 4. The kernel heap

Frames are 4 KiB each, far too big for allocating a 32-byte structure. The heap sits on top and hands out any size.

It lives at virtual address `0xD0000000`, well away from the identity-mapped RAM, and can grow up to 16 MiB. It starts with 60 KiB. When it runs out, `heap_grow` takes frames from the PMM and maps them right after the current end with `paging_map`. This is the first use of paging for something other than an identity map.

### How blocks are tracked

Every allocation is preceded by a 16-byte **header**:

```
+--------+--------+--------+--------+----------------------+
| magic  |  size  |  free  |  next  |   payload ...        |
+--------+--------+--------+--------+----------------------+
```

The headers link every block, free or not, into a list in address order. `kmalloc(n)` returns a pointer to the payload, just after the header.

- **`kmalloc`** rounds the size up to a multiple of 16, then takes the first free block that is large enough (**first fit**). If the block is much bigger than needed, it is **split** in two, and the rest stays free. If no block fits, the heap grows
- **`kfree`** finds the header just before the pointer, checks the `magic` number and the free flag (catching double frees and bad pointers) and marks the block free. Then it **coalesces**: neighbouring free blocks are merged into one, so memory doesn't break into useless small pieces

This is a simple design, and it is slow for big heaps because it walks a list. It's good enough for now, and the easiest to understand.

## 5. kprintf

Building output with `term_write`, `term_dec` and `put_hex32` gets clumsy. `kprintf` works like C's `printf`: `kprintf("free: %u KiB\n", n)`. It supports `%s`, `%c`, `%d`, `%u`, `%x`, `%p` and `%%`. It reads its extra arguments with `va_arg` from `<stdarg.h>`, one of the few headers that exists even without an OS.

## 6. The self-test

On boot, `memory_selftest` checks:

- frames can be allocated, are different, and the free count returns after freeing
- three heap blocks don't overlap and keep their contents
- after freeing them, a larger block fits (so merging works)
- a 200 KiB allocation forces the heap to grow into freshly mapped pages
- no bad frees were recorded

If anything fails the boot log shows `[FAIL]`, and CI turns red. Run `memtest` in the shell to run it again.

## The boot sequence now

1. serial and screen, GDT, IDT, PIC, timer, keyboard, `sti` (as in PHASE1.md)
2. `pmm_init`: read the memory map, build the bitmap
3. `paging_init`: identity-map RAM, turn paging on
4. `heap_init`: map the first heap pages
5. `memory_selftest`
6. start the shell

## Try it

1. Run `mem`, then `memtest`, then `mem` again. Does anything change?
2. Run `pagefault` and read the panic screen. What address faulted, and why?
3. Change `PMM_LIMIT` in `mem.c` and watch what `mem` reports. Start QEMU with different amounts of memory (`-m 32M`, `-m 512M`).
4. Add a command `alloc N` that calls `kmalloc(N)` and prints the pointer, and `free` to release it. Allocate several, free the middle one, then allocate again. Does the block get reused?
5. Make `kmalloc` zero the memory it returns (this is what `kcalloc` does).
6. Harder: change the heap to **best fit** (pick the smallest block that is big enough) and compare how fragmented it gets.
7. Harder: write a function that prints every block in the heap (address, size, free or used).

## What comes next

Phase 2: processes. A scheduler to switch between tasks, system calls, and running programs in user mode. Paging is what keeps those programs apart, so each will get its own page directory.

## Debugging memory bugs

- Paging bugs usually end in a triple fault. Use QEMU's `-no-reboot -no-shutdown -d int` to find the first fault
- In QEMU's monitor (`Ctrl-A C` in `-nographic` mode), `info mem` and `info tlb` show the current mappings
- Heap corruption shows up as the `magic` number getting overwritten. If `kfree` ignores a pointer, that is a clue (`bad_frees` counts them)
