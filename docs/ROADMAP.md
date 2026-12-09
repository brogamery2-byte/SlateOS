# SlateOS roadmap

The goal is a real, bootable operating system that starts as a console and later gets a desktop. Each phase should boot and be usable before the next one starts.

## Phase 0 - Boot and console (done)

- [x] Multiboot entry, stack, jump into C
- [x] VGA text console and serial console
- [x] PS/2 keyboard input
- [x] Tiny built-in shell
- [x] Build system, QEMU smoke test in CI, bootable ISO

## Phase 1 - Kernel fundamentals (done)

- [x] GDT and IDT, CPU exception handlers
- [x] PIC remap, timer (PIT), interrupt-driven keyboard
- [x] Physical memory manager (from the bootloader memory map)
- [x] Paging and a kernel heap (`kmalloc`)
- [x] `printf`-style kernel logging (`kprintf`)

See [PHASE1.md](PHASE1.md) for interrupts and [MEMORY.md](MEMORY.md) for memory.

## Phase 2 - Processes (in progress)

- [x] Tasks and a preemptive round-robin scheduler (kernel threads), see [PROCESSES.md](PROCESSES.md)
- [ ] Make the heap and the console safe against task switches (locks)
- [ ] System calls and user mode (ring 3)
- [ ] Per-process address spaces
- [ ] ELF loader
- [ ] Minimal C library for user programs

## Phase 3 - Storage and filesystem

- [ ] Initial ramdisk (initrd) so programs can ship with the kernel
- [ ] Virtual filesystem layer
- [ ] Disk driver (ATA first)
- [ ] FAT32 or ext2, read-only first, then read-write

## Phase 4 - Console userland and the Toolbox

- [ ] Move the shell out of the kernel into a user program
- [ ] Terminal app with line editing and history
- [ ] Slate Toolbox ported as user programs: zip, unzip, file search and the rest of the set from Slate
- [ ] Notes app (as in Slate)
- [ ] Tools reused from earlier projects, where they make sense

## Phase 5 - Graphics

- [ ] Framebuffer mode through the bootloader
- [ ] Drawing primitives and a bitmap font
- [ ] Mouse driver

## Phase 6 - Desktop

- [ ] Window manager and compositor
- [ ] Desktop shell: wallpaper, dock or taskbar, launcher
- [ ] Apps: terminal, file manager, notes, settings
- [ ] Slate look and feel, including the Slate logo at boot

## Phase 7 - Hardware and networking

- [ ] USB (keyboard, mouse, storage)
- [ ] Network card driver and a TCP/IP stack

## Design notes

- **i686 first.** 32-bit x86 with GRUB and Multiboot is the simplest way to get a working kernel. A move to x86_64 with UEFI is a likely step around phases 2 to 3, before the codebase gets large.
- **Console before desktop.** Everything the desktop needs (memory, processes, filesystem) is built and tested through the console first.
- **Test in QEMU.** CI boots every commit in QEMU and checks the serial output, so regressions show up early.
- **Memory limits for now.** The page allocator manages the first 1 GiB of RAM, and the heap can grow to 16 MiB. Both are constants in `src/mem.c`.
- **Code layout.** Memory lives in `src/mem.c`, tasks in `src/task.c` and `src/switch.s`. Console, interrupts, timer, keyboard and the shell are still together in `src/kernel.c`, and get split into modules once more of the kernel needs to share them.
- **Open decisions:** kernel language (C now, Rust possible later), filesystem choice, how Toolbox tools are packaged.
