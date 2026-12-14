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
- [x] Process control: `fork`, `exec` and `waitpid`, zombies and exit codes, shared open files, `spawn`, and a shell written as a program (`sh`), see [PROCESS_CONTROL.md](PROCESS_CONTROL.md)
- [ ] Make the heap and the console safe against task switches (locks)
- [ ] Pipes and redirection (`dup2`, `pipe`), signals
- [ ] Copy on write for `fork`

## Phase 3 - Storage and filesystem (in progress)

- [x] Initial ramdisk (initrd): a tar archive built into the kernel, see [FILESYSTEM.md](FILESYSTEM.md)
- [x] Virtual filesystem layer with mount points (initrd at `/`, a RAM disk at `/tmp`)
- [x] File system calls (`open`, `read`, `write`, `close`, `lseek`, `stat`, `readdir`, `mkdir`, `unlink`) and per-process file descriptors
- [x] `fopen`, `fgets`, `fprintf`, `opendir` and friends in the C library
- [x] Programs are loaded from files in `/bin` instead of from inside the kernel
- [x] ATA (IDE) disk driver: PIO, LBA28, with a safe read/write self-test, see [STORAGE.md](STORAGE.md)
- [x] Block device layer and MBR partitions (`hda`, `hda1`), shell commands `disks` and `sector`
- [ ] A disk file system that survives a reboot: FAT32, read-only first, then read-write, mounted at `/disk`
- [ ] Current directory per process, and relative paths
- [ ] Device files (`/dev/null`, `/dev/zero`, the console)
- [ ] More storage drivers: SATA (AHCI), NVMe, VirtIO block. And GPT partitions, DMA and interrupts for the disk

## Phase 4 - Console userland and the Toolbox

- [ ] Move the shell out of the kernel into a user program, with pipes and redirection
  - [x] A first user-mode shell exists (`sh`): it runs programs, waits for them and supports `&`. The kernel's own shell is still what starts at boot
- [ ] Terminal app with line editing and history
- [ ] Slate Toolbox ported as user programs: zip, unzip, file search and the rest of the set from Slate
  - [x] First tools exist: `ls`, `cat`, `wc`, `cp`, `rm`, `mkdir`, `write`, `echo`, `calc`
  - [ ] `find`, `grep`, `head`, `tail`, `zip`, `unzip`, ...
- [ ] Notes app (as in Slate)
- [ ] Tools reused from earlier projects, where they make sense

## Phase 4b - Users, permissions and sudo

This needs the pieces before it: accounts live in files (a disk that survives reboots, phase 3), and logging in and switching users needs a shell and programs running in user mode (phases 2 and 4).

- [ ] Every process has a user id and group id, root is 0 (a small step that can come before the disk file system). Children inherit them across `fork` and `exec`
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

## Phase 8 - Updates and boot control (OTA)

The goal: SlateOS can update itself, and the owner decides which versions may be installed and which may boot. A version can be blocked in two separate ways:

- **blocked from being updated to**: the updater refuses to install it
- **blocked from booting**: it can stay on the disk, but the machine will not start it

### Who is the blocklist protecting from whom?

A blocklist that is a plain file on the disk can be edited by anyone who can write to the disk, and that would make the block pointless. What it needs depends on the situation:

- **The owner blocks a version on their own machine.** The owner can change the file anyway, so a local file is enough. Its job is to keep mistakes out
- **A publisher revokes a bad release on machines it doesn't control** (a version with a security hole, say). Then the blocklist must come from the publisher and be **signed**, so a local edit is detected. It also needs a **sequence number**, so an old copy of the list can't be put back, and a **last known good copy** with an expiry date, so a machine that is offline still has a rule to follow
- Someone with **full control of the disk** can replace the bootloader too. No file format fixes that. What stops it is Secure Boot style signing of the first stage, which is a possible later goal

### The plan

- [ ] Versioned releases: every version published under its own tag, with a manifest (version, file hashes, signature) instead of the single rolling `nightly`
- [ ] Several kernel versions installed side by side on the disk (needs a disk file system)
- [ ] A small **boot manager** that runs before any kernel. It checks the signed policy, lists only the allowed versions in the boot menu, and refuses to start a blocked one. A blocked version never gets to run, because the check is made by code that is not part of that version
- [ ] An optional **online check** in the boot manager: fetch the latest signed list from the web, with a time limit, before starting the main system. If the web is not reachable, use the last known good copy. A "strict" mode can refuse to boot when the list is too old. This needs the network stack (phase 7) in the boot manager
- [ ] An **update policy** the updater obeys: blocked versions, a minimum version, and which release channel to follow
- [ ] Hashes (SHA-256) and digital signatures (Ed25519), so only genuine releases can be installed and the policy can't be forged
- [ ] A local updater first (`slateup`): install an update from a file or a disk, with no network needed
- [ ] Safe updates: put the new version in a spare slot, try it once, keep the old one as a fallback and roll back by itself if the new one fails to start
- [ ] Updates over the air: download from a server. Needs the network stack, and either TLS or a plain connection with signed manifests
- [ ] Updating only by root (needs users, phase 4b)

## Design notes

- **i686 first.** 32-bit x86 with GRUB and Multiboot is the simplest way to get a working kernel. A move to x86_64 with UEFI is a likely step around phases 2 to 3, before the codebase gets large.
- **Console before desktop.** Everything the desktop needs (memory, processes, filesystem) is built and tested through the console first.
- **Test in QEMU.** CI boots every commit in QEMU and checks the serial output, so regressions show up early. The boot log includes self-tests for memory, the file system, the disk, the scheduler, the ELF loader, user mode, the C library, the file calls and fork/exec/wait, and CI also checks that processes are isolated from each other and that the disk test leaves the disk as it found it.
- **Memory limits for now.** The page allocator manages the first 1 GiB of RAM, and the heap can grow to 16 MiB. Both are constants in `src/mem.c`. A user process can have a heap of up to 6 MiB.
- **Code layout.** Memory lives in `src/mem.c`, tasks in `src/task.c` and `src/switch.s`, process control in `src/process.c`, segments in `src/gdt.c`, user programs in `src/user.c`, `src/elf.c` and `user/` (with the C library in `user/libc/`), files in `src/vfs.c`, `src/fs_tar.c`, `src/fs_ram.c` and `src/fsys.c`, disks in `src/blk.c` and `src/ata.c`. Console, interrupts, timer, keyboard, system calls and the shell are still together in `src/kernel.c`, and get split into modules once more of the kernel needs to share them.
- **Open decisions:** kernel language (C now, Rust possible later), how Toolbox tools are packaged.
