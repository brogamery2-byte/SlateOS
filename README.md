# SlateOS

A from-scratch operating system. It starts as a console, then grows a desktop.

SlateOS is the predecessor of **Slate**, the custom ROM for Nyxian. The long-term plan is to bring the Slate Toolbox and the tools from earlier projects over to run natively on SlateOS.

> Status: **phase 2, part 1**. The kernel boots, handles interrupts, manages memory and now runs several tasks at once with a preemptive scheduler. User mode, programs and a filesystem are still to come. See [docs/ROADMAP.md](docs/ROADMAP.md).

**New to OS development?** Read [HOWWORK.md](HOWWORK.md). It explains how the code works step by step, and how to start writing an OS of your own. Then read [docs/PHASE1.md](docs/PHASE1.md) (interrupts), [docs/MEMORY.md](docs/MEMORY.md) (memory) and [docs/PROCESSES.md](docs/PROCESSES.md) (tasks and the scheduler).

## What works today

- Boots through Multiboot (GRUB, or QEMU `-kernel`) on 32-bit x86 (i686)
- VGA text console (80x25) with scrolling and a hardware cursor, and a serial console on COM1 (used by CI)
- `kprintf` for formatted kernel output
- Own GDT and IDT, with a `KERNEL PANIC` screen for CPU exceptions (including page fault details)
- PIC remapping and a 100 Hz timer
- Interrupt-driven PS/2 keyboard with Shift support
- Physical memory manager, paging (page 0 unmapped) and a growing kernel heap with `kmalloc` and `kfree`
- Tasks (kernel threads) with context switching and a preemptive round-robin scheduler, plus `task_sleep`, `task_kill` and an idle task
- Boot-time self-tests for memory and the scheduler
- Built-in shell: `help`, `version`, `about`, `echo`, `uptime`, `mem`, `memtest`, `ps`, `spawn`, `kill`, `toolbox`, `clear`, `crash`, `pagefault`, `reboot`, `halt`

The `toolbox` command only lists the tools that are planned. They are not implemented yet.

## Try the scheduler

```
slate> spawn spin
slate> spawn worker
slate> ps
slate> kill 3
```

`spin` counts as fast as it can and `worker` counts ten times a second. The shell stays responsive because the timer interrupt takes the CPU away from `spin` every 10 ms.

## Build and run

You need: `gcc` with 32-bit support, `ld`, `make`, and `qemu-system-i386`. For the ISO you also need `grub-mkrescue`, `xorriso` and `mtools`.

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

GitHub Actions builds the kernel and ISO on every push, boots both in QEMU and checks the boot log on the serial port, including the memory and scheduler self-tests. On pushes to `main` it also publishes `slateos.iso` and `slateos.bin` as the **nightly** release.

## Layout

```
src/boot.s              Multiboot header and entry point
src/interrupt.s         GDT/IDT loaders and interrupt entry stubs
src/switch.s            Context switch and the start of new tasks
src/kernel.c            Console, interrupts, timer, keyboard and the shell
src/mem.c, src/mem.h    Page allocator, paging and the kernel heap
src/task.c, src/task.h  Tasks and the scheduler
src/cpu.h               Disabling and restoring interrupts
linker.ld               Kernel memory layout
iso/boot/grub/grub.cfg  GRUB menu entry for the ISO
HOWWORK.md              How it works, and how to write your own OS
docs/PHASE1.md          How interrupts work
docs/MEMORY.md          How memory management works
docs/PROCESSES.md       How tasks and the scheduler work
docs/ROADMAP.md         Plan from console to desktop
.github/workflows/      CI
.devcontainer/          Codespaces setup
```

## License

MIT. See [LICENSE](LICENSE).
