# SlateOS

A from-scratch operating system. It starts as a console, then grows a desktop.

SlateOS is the predecessor of **Slate**, the custom ROM for Nyxian. The long-term plan is to bring the Slate Toolbox and the tools from earlier projects over to run natively on SlateOS.

> Status: **stage 0**. The kernel boots, prints to the screen and a serial port, reads the keyboard and runs a tiny built-in shell. There is no memory management, multitasking or filesystem yet. See [docs/ROADMAP.md](docs/ROADMAP.md).

**New to OS development?** Read [HOWWORK.md](HOWWORK.md). It explains how the code works step by step, and how to start writing an OS of your own.

## What works today

- Boots through Multiboot (GRUB, or QEMU `-kernel`) on 32-bit x86 (i686)
- VGA text console (80x25) with scrolling and a hardware cursor
- Serial console on COM1 (output and input), used by CI
- PS/2 keyboard input with Shift support
- Built-in shell: `help`, `version`, `about`, `echo`, `mem`, `toolbox`, `clear`, `reboot`, `halt`

The `toolbox` command only lists the tools that are planned. They are not implemented yet.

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

GitHub Actions builds the kernel and ISO on every push, boots it in QEMU and checks that the boot banner appears on the serial port. The ISO is uploaded as a build artifact.

## Layout

```
src/boot.s              Multiboot header and entry point
src/kernel.c            Console drivers and the shell
linker.ld               Kernel memory layout
iso/boot/grub/grub.cfg  GRUB menu entry for the ISO
HOWWORK.md              How it works, and how to write your own OS
docs/ROADMAP.md         Plan from console to desktop
.github/workflows/      CI
.devcontainer/          Codespaces setup
```

## License

MIT. See [LICENSE](LICENSE).
