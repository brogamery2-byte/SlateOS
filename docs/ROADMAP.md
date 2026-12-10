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

## Phase 2 - Processes (nearly done)

- [x] Tasks and a preemptive round-robin scheduler (kernel threads), see [PROCESSES.md](PROCESSES.md)
- [x] System calls and user mode (ring 3), memory protection, user programs, see [USERMODE.md](USERMODE.md)
- [x] Per-process address spaces (several user programs at once), see [ADDRESS_SPACES.md](ADDRESS_SPACES.md)
- [x] ELF loader: programs are real ELF executables, validated before loading, see [ELF.md](ELF.md)
- [x] C library for user programs: printf, malloc, string functions, argc/argv, see [LIBC.md](LIBC.md)
- [x] System calls for memory (`sbrk`) and keyboard input (`getchar`)
- [ ] Make the heap and the console safe against task switches (locks)
- [ ] Process control: `fork`, `exec` and `wait`, so programs can start programs

## Phase 3 - Storage and filesystem

- [ ] Initial ramdisk (initrd) so programs can ship with the kernel
- [ ] Virtual filesystem layer
- [ ] File system calls (`open`, `read`, `write`, `close`) and `fopen`, `fgets`, `fprintf` in the C library
- [ ] Disk driver (ATA first)
- [ ] FAT32 or ext2, read-only first, then read-write
- [ ] Load programs from files instead of from inside the kernel

## Phase 4 - Console userland and the Toolbox

- [ ] Move the shell out of the kernel into a user program
- [ ] Terminal app with line editing and history
- [ ] Slate Toolbox ported as user programs: zip, unzip, file search and the rest of the set from Slate
- [ ] Notes app (as in Slate)
- [ ] Tools reused from earlier projects, where they make sense

## Phase 4b - Users, permissions and sudo

This needs the pieces before it: accounts live in files (phase 3), and logging in and switching users needs a shell and programs running in user mode (phases 2 and 4).

- [ ] Every process has a user id and group id, root is 0 (a small step that can come before the filesystem)
- [ ] Privileged system calls (rebooting, killing other users' processes, changing the clock) only for root
- [ ] File owners and permission bits (read, write, execute) checked by the kernel
- [ ] `/etc/passwd`-style account files and password hashing (SHA-256 with a salt)
- [ ] A `login` program at boot
- [ ] `su` and `sudo`: a program that runs a command as root after checking the password and a list of allowed users (`/etc/sudoers`)
- [ ] Commands `whoami`, `id`, `useradd`, `passwd`, `chmod`, `chown`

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
- **Test in QEMU.** CI boots every commit in QEMU and checks the serial output, so regressions show up early. The boot log includes self-tests for memory, the scheduler, the ELF loader, user mode and the C library, and CI also checks that processes are isolated from each other.
- **Memory limits for now.** The page allocator manages the first 1 GiB of RAM, and the heap can grow to 16 MiB. Both are constants in `src/mem.c`. A user process can have a heap of up to 6 MiB.
- **Code layout.** Memory lives in `src/mem.c`, tasks in `src/task.c` and `src/switch.s`, segments in `src/gdt.c`, user programs in `src/user.c`, `src/elf.c` and `user/` (with the C library in `user/libc/`). Console, interrupts, timer, keyboard, system calls and the shell are still together in `src/kernel.c`, and get split into modules once more of the kernel needs to share them.
- **Open decisions:** kernel language (C now, Rust possible later), filesystem choice, how Toolbox tools are packaged.
