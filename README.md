# SlateOS

A from-scratch operating system. It starts as a console, then grows a desktop.

SlateOS is the predecessor of **Slate**, the custom ROM for Nyxian. The long-term plan is to bring the Slate Toolbox and the tools from earlier projects over to run natively on SlateOS.

> Status: **phase 2, nearly done**. The kernel boots, handles interrupts, manages memory, runs several tasks at once and runs real ELF programs in user mode (ring 3), each in a private address space. Programs are written in C against a small C library with `printf`, `malloc` and command line arguments. A filesystem, the Toolbox and users are still to come. See [docs/ROADMAP.md](docs/ROADMAP.md).

**New to OS development?** Read [HOWWORK.md](HOWWORK.md). It explains how the code works step by step, and how to start writing an OS of your own. Then read [docs/PHASE1.md](docs/PHASE1.md) (interrupts), [docs/MEMORY.md](docs/MEMORY.md) (memory), [docs/PROCESSES.md](docs/PROCESSES.md) (tasks and the scheduler), [docs/USERMODE.md](docs/USERMODE.md) (user mode and system calls), [docs/ADDRESS_SPACES.md](docs/ADDRESS_SPACES.md) (private memory for each program), [docs/ELF.md](docs/ELF.md) (loading executables) and [docs/LIBC.md](docs/LIBC.md) (the C library).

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
- **C library**: `printf`, `malloc` (on top of an `sbrk` system call), string functions, `qsort`, `argc`/`argv`, keyboard input
- Programs: `hello`, `evil`, `counter`, `echo`, `calc` and `libctest`
- Boot-time self-tests for memory, the scheduler, the ELF loader, user mode and the C library, plus an isolation check in CI
- Built-in shell: `help`, `version`, `about`, `echo`, `uptime`, `mem`, `memtest`, `ps`, `spawn`, `kill`, `run`, `start`, `elfinfo`, `toolbox`, `clear`, `crash`, `pagefault`, `reboot`, `halt`

The `toolbox` command only lists the tools that are planned. They are not implemented yet.

## Try it

```
slate> run hello          a user program: prints, sleeps, exits
slate> run echo hello there   a program with arguments
slate> run calc           an interactive calculator (type quit to leave)
slate> run evil           a program that tries to read kernel memory
slate> start counter      start a program in the background
slate> start counter      ... and a second copy of it
slate> ps
slate> elfinfo hello      look at the ELF file the loader reads
slate> spawn spin         a busy kernel task
slate> kill 3
```

`evil` gets stopped by the CPU, and the kernel keeps running. Both `counter` copies print the same address for their variable and each counts from 101 to 105 by itself, because each has its own memory.

## Build and run

You need: `gcc` with 32-bit support, `ld`, `strip`, `make`, and `qemu-system-i386`. For the ISO you also need `grub-mkrescue`, `xorriso` and `mtools`.

On Ubuntu/Debian:

```sh
sudo apt-get install -y build-essential gcc-multilib grub-pc-bin grub-common xorriso mtools qemu-system-x86
```

The repo includes a dev container, so a GitHub Codespace installs all of this for you.

```sh
make                # build build/slateos.bin
make run-headless   # boot in QEMU, console in your terminal (exit: Ctrl-A then X)
make run            # boot in a QEMU window (needs a display)
make iso            # build build/slateos.iso (bootable with GRUB)
make run-iso        # boot the ISO in QEMU
```

GitHub Actions builds the kernel and ISO on every push, boots both in QEMU and checks the boot log on the serial port, including the memory, scheduler, ELF loader, user-mode and C library self-tests and the isolation between processes. On pushes to `main` it also publishes `slateos.iso` and `slateos.bin` as the **nightly** release.

## Layout

```
src/boot.s              Multiboot header and entry point
src/interrupt.s         GDT/IDT loaders and interrupt entry stubs
src/switch.s            Context switch, new tasks, jump into user mode
src/kernel.c            Console, interrupts, system calls, timer, keyboard, shell
src/gdt.c, src/gdt.h    Segments (kernel and user) and the TSS
src/mem.c, src/mem.h    Page allocator, paging, address spaces and the kernel heap
src/task.c, src/task.h  Tasks and the scheduler
src/elf.c, src/elf.h    The ELF loader
src/user.c, src/user.h  Starting user programs: stack, arguments, heap (sbrk)
src/syscall.h           System call numbers
src/userprog.s          Embeds the built user programs (ELF files) in the kernel
src/cpu.h               Disabling and restoring interrupts
user/                   User programs (hello.c, calc.c, ...)
user/libc/              The C library: crt0.s, string.c, stdio.c, stdlib.c, headers
user/usys.h             Raw system call wrappers, used by the C library
linker.ld               Kernel memory layout
iso/boot/grub/grub.cfg  GRUB menu entry for the ISO
HOWWORK.md              How it works, and how to write your own OS
docs/                   PHASE1, MEMORY, PROCESSES, USERMODE, ADDRESS_SPACES, ELF, LIBC guides and the ROADMAP
.github/workflows/      CI
.devcontainer/          Codespaces setup
```

## License

MIT. See [LICENSE](LICENSE).
