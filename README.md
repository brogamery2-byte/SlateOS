# SlateOS

A from-scratch operating system. It starts as a console, then grows a desktop.

SlateOS is the predecessor of **Slate**, the custom ROM for Nyxian. The long-term plan is to bring the Slate Toolbox and the tools from earlier projects over to run natively on SlateOS.

> Status: **phase 3, storage, and phase 2 finished**. The kernel boots, handles interrupts, manages memory, runs several tasks at once and runs real ELF programs in user mode (ring 3), each in a private address space. Programs can **start programs** with `fork`, `exec` and `waitpid`, and there is a shell written as a program. It has a file system (an initial ramdisk with the programs in `/bin`, and a RAM disk in `/tmp`) and a disk driver that finds IDE disks and partitions. A file system on the disk, so that files survive a reboot, comes next, then pipes, the Toolbox, users and updates. See [docs/ROADMAP.md](docs/ROADMAP.md).

**New to OS development?** Read [HOWWORK.md](HOWWORK.md). It explains how the code works step by step, and how to start writing an OS of your own. Then read [docs/PHASE1.md](docs/PHASE1.md) (interrupts), [docs/MEMORY.md](docs/MEMORY.md) (memory), [docs/PROCESSES.md](docs/PROCESSES.md) (tasks and the scheduler), [docs/USERMODE.md](docs/USERMODE.md) (user mode and system calls), [docs/ADDRESS_SPACES.md](docs/ADDRESS_SPACES.md) (private memory for each program), [docs/ELF.md](docs/ELF.md) (loading executables), [docs/LIBC.md](docs/LIBC.md) (the C library), [docs/FILESYSTEM.md](docs/FILESYSTEM.md) (files), [docs/STORAGE.md](docs/STORAGE.md) (disks) and [docs/PROCESS_CONTROL.md](docs/PROCESS_CONTROL.md) (fork, exec and wait).

## What works today

- Boots through Multiboot (GRUB, or QEMU `-kernel`) on 32-bit x86 (i686)
- VGA text console (80x25) with scrolling and a hardware cursor, and a serial console on COM1 (used by CI)
- `kprintf` for formatted kernel output
- Own GDT, TSS and IDT, with a `KERNEL PANIC` screen for CPU exceptions (including page fault details)
- PIC remapping and a 100 Hz timer
- Interrupt-driven PS/2 keyboard with Shift support
- Physical memory manager, paging (page 0 unmapped) and a growing kernel heap with `kmalloc` and `kfree`
- Tasks (kernel threads) with context switching and a preemptive round-robin scheduler, plus `task_sleep`, `task_kill` and an idle task
- **User mode (ring 3)**: system calls through `int 0x80`, and the kernel survives a crashing program
- **Address spaces**: every user process has its own page tables, so several programs run at once and cannot see each other's memory
- **ELF loader**: user programs are ELF executables, checked carefully before they are loaded, with `.bss` support
- **C library**: `printf`, `malloc` (on top of an `sbrk` system call), string functions, `qsort`, `argc`/`argv`, keyboard input, and files (`fopen`, `fgets`, `opendir`, ...)
- **File system**: a virtual file system (VFS) with an initial ramdisk (a tar archive inside the kernel, mounted at `/`, read-only) and a RAM disk (mounted at `/tmp`, read-write). Per-process file descriptors
- **Programs are files**: they are loaded from `/bin`, and the shell runs any program by name (end a line with `&` for the background)
- **Process control**: `fork` (copies the address space), `exec` (replaces the program), `waitpid` with exit codes, zombies and `WNOHANG`, open files shared between parent and child, and `spawn`
- **Disks**: an ATA (IDE) driver using PIO and LBA28, a block device layer, MBR partitions (`hda`, `hda1`...), and a safe read/write self-test
- Programs: `hello`, `evil`, `counter`, `echo`, `calc`, `sh`, `libctest`, `filetest`, `forktest`, and the first tools `ls`, `cat`, `wc`, `cp`, `rm`, `mkdir` and `write`
- Boot-time self-tests for memory, the file system, the disk, the scheduler, the ELF loader, user mode, the C library, the file calls and fork/exec/wait, plus an isolation check in CI
- Built-in shell: `help`, `version`, `about`, `echo`, `uptime`, `mem`, `memtest`, `disks`, `sector`, `ps`, `spawn`, `kill`, `run`, `start`, `elfinfo`, `clear`, `crash`, `pagefault`, `reboot`, `halt`

## Try it

```
slate> ls /                         the top of the file system
slate> ls /bin                      every program
slate> cat /etc/motd
slate> wc /home/welcome.txt         lines, words, bytes
slate> write /tmp/note.txt hello from SlateOS
slate> cat /tmp/note.txt
slate> calc                         an interactive calculator (type quit to leave)
slate> hello                        a user program: prints, sleeps, exits
slate> evil                         a program that tries to read kernel memory
slate> counter &                    start a program in the background
slate> ps
slate> sh                           a shell that is a program (leave it with: exit)
sh> ls /bin
sh> echo hello from a child
sh> exit
slate> disks                        disks and partitions (needs a disk, see below)
```

Files in `/tmp` are lost when the machine restarts. `/` is read-only.

## Build and run

You need: `gcc` with 32-bit support, `ld`, `strip`, `tar`, `make`, and `qemu-system-i386`. For the ISO you also need `grub-mkrescue`, `xorriso` and `mtools`, and for `make disk` the `sfdisk` tool.

On Ubuntu/Debian:

```sh
sudo apt-get install -y build-essential gcc-multilib grub-pc-bin grub-common xorriso mtools qemu-system-x86
```

The repo includes a dev container, so a GitHub Codespace installs all of this for you.

```sh
make                # build build/slateos.bin
make disk           # create disk.img, a 16 MiB test disk (the run targets attach it)
make run-headless   # boot in QEMU, console in your terminal (exit: Ctrl-A then X)
make run            # boot in a QEMU window (needs a display)
make iso            # build build/slateos.iso (bootable with GRUB)
make run-iso        # boot the ISO in QEMU
```

GitHub Actions builds the kernel and ISO on every push, boots both in QEMU with a test disk and checks the boot log on the serial port, including all the self-tests, the isolation between processes and that the disk test leaves the disk unchanged. On pushes to `main` it also publishes `slateos.iso` and `slateos.bin` as the **nightly** release. To use a disk in UTM, add an IDE drive to the virtual machine (see [docs/STORAGE.md](docs/STORAGE.md)).

## Layout

```
src/boot.s              Multiboot header and entry point
src/interrupt.s         GDT/IDT loaders and interrupt entry stubs
src/switch.s            Context switch, new tasks, jump into user mode, return from fork
src/kernel.c            Console, interrupts, system calls, timer, keyboard, shell
src/regs.h              The registers saved on every interrupt and system call
src/gdt.c, src/gdt.h    Segments (kernel and user) and the TSS
src/mem.c, src/mem.h    Page allocator, paging, address spaces and the kernel heap
src/task.c, src/task.h  Tasks and the scheduler, zombies and wait
src/process.c           fork, exec and wait
src/elf.c, src/elf.h    The ELF loader
src/user.c, src/user.h  Starting user programs from files: stack, arguments, heap (sbrk)
src/vfs.c, src/vfs.h    The virtual file system: paths, mounts, open files
src/fs_tar.c            The initial ramdisk file system (read-only tar archive)
src/fs_ram.c            The RAM disk file system (read-write)
src/fsys.c, src/fsys.h  File system calls and file descriptors
src/blk.c, src/blk.h    Block devices: disks, partitions, safe sector access
src/ata.c               The ATA (IDE) disk driver
src/initrd.s            Embeds the initrd archive in the kernel
src/kstring.c           memcpy, strlen, ... for the kernel
src/syscall.h           System call numbers, flags and structures
src/cpu.h               Disabling and restoring interrupts
initrd/                 Files that go into the initial ramdisk (/etc, /home, ...)
user/                   User programs (hello.c, sh.c, ls.c, ...)
user/libc/              The C library: crt0.s, string.c, stdio.c, stdlib.c, file.c, process.c, headers
user/usys.h             Raw system call wrappers, used by the C library
linker.ld               Kernel memory layout
iso/boot/grub/grub.cfg  GRUB menu entry for the ISO
HOWWORK.md              How it works, and how to write your own OS
docs/                   PHASE1, MEMORY, PROCESSES, USERMODE, ADDRESS_SPACES, ELF, LIBC, FILESYSTEM, STORAGE, PROCESS_CONTROL guides and the ROADMAP
.github/workflows/      CI
.devcontainer/          Codespaces setup
```

## License

MIT. See [LICENSE](LICENSE).
