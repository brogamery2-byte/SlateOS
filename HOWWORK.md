# How SlateOS works

This file explains the SlateOS code from the bottom up, for someone who is learning to program. Read it with the source files open next to it. Nothing here is magic: an operating system is just a program, and this page shows what that program does.

It describes **stage 0**, the code that exists today. As new phases land, this file grows with them.

## 1. The big picture

An operating system (OS) is the first program that runs on a computer. It sits between the hardware (screen, keyboard, disk, memory) and the programs you want to run. A full OS eventually:

- hands out memory to programs
- shares the CPU between programs
- talks to hardware through drivers
- stores files
- shows a screen (a console first, a desktop later)

Stage 0 only does the first small steps: it starts up, shows text on the screen, reads the keyboard and runs a tiny shell. No other program runs. The kernel is the only program, and it has the whole machine to itself.

Two words you will see a lot:

- **Kernel**: the core of the OS, the part that has full control of the hardware. `src/kernel.c` is our kernel.
- **Bare metal**: running directly on the hardware with no OS underneath. There is no `printf`, no `malloc`, no files. Everything has to be written from scratch.

## 2. What happens when the computer starts

1. You power on. The CPU runs the firmware (BIOS or UEFI), which checks the hardware.
2. The firmware finds a bootable disk and runs the **bootloader** on it. We use an existing bootloader called GRUB, so we don't have to write one yet.
3. GRUB reads `iso/boot/grub/grub.cfg`, finds our kernel file and loads it into memory at address 1 MiB (0x100000).
4. GRUB jumps to our entry point, `_start`.
5. `_start` sets up a stack and calls the C function `kernel_main`.
6. `kernel_main` prints a banner and then loops forever running the shell.

GRUB and our kernel agree on how to hand over control through a standard called **Multiboot**. Our kernel announces that it speaks Multiboot with a small header, and GRUB promises a known machine state in return:

- the CPU is in 32-bit protected mode
- interrupts are off
- paging (virtual memory) is off
- register `EAX` holds the magic number `0x2BADB002`, which proves a Multiboot loader started us
- register `EBX` holds the address of a structure with information from the bootloader (for example, how much memory there is)
- **there is no stack yet**, so setting one up is our first job

QEMU can also skip GRUB and load the kernel file directly (`qemu-system-i386 -kernel ...`). It speaks Multiboot too, so the same file works both ways.

## 3. src/boot.s - the very first code

This is assembly language: one line is roughly one CPU instruction. It is written in AT&T syntax, which is what GCC's assembler uses (`mov source, destination`, registers start with `%`).

**The Multiboot header**

```
.long MAGIC       # 0x1BADB002
.long FLAGS       # what we ask GRUB for
.long CHECKSUM    # makes MAGIC + FLAGS + CHECKSUM equal zero
```

GRUB scans the start of the kernel file for these three numbers. The checksum is a safety check so random data is not mistaken for a header. `FLAGS` asks for two things: align things on 4 KiB boundaries, and give us memory information.

The header sits in its own section called `.multiboot`. The linker script (next section) makes sure that section is placed first in the file.

**The stack**

```
stack_bottom:
.skip 16384
stack_top:
```

The stack is memory that functions use for local variables and for remembering where to return to. We reserve 16 KiB for it in the `.bss` section (memory that starts out zeroed and takes no space in the file). On x86 the stack grows **downward**, so the stack pointer starts at the top.

**The entry point**

```
_start:
    mov $stack_top, %esp
    push %ebx
    push %eax
    call kernel_main
```

- `mov $stack_top, %esp` points the stack pointer register at our stack. Without this, `call` would crash.
- `push %ebx` and `push %eax` put the two values GRUB gave us on the stack. In 32-bit C, function arguments are passed on the stack, last argument first. So `kernel_main(magic, mbi_addr)` receives `EAX` as the first argument and `EBX` as the second.
- `call kernel_main` jumps into our C code.

If `kernel_main` ever returned, the code after it runs `cli` (turn interrupts off) and then `hlt` (stop the CPU until something wakes it) in a loop, so the machine just sits there instead of running random memory.

## 4. linker.ld - where things go in memory

The compiler turns each source file into an object file. The **linker** combines them into one kernel file and decides the memory address of every piece. Normally the OS does this job for you. We have no OS, so we write the layout ourselves.

```
. = 1M;
```

This means: start placing things at address 1 MiB. Below that is memory the PC uses for its own purposes (the BIOS, video memory and more), so kernels conventionally load at 1 MiB.

Then come the sections, each aligned to 4 KiB:

| Section   | Holds                                   |
|-----------|-----------------------------------------|
| `.text`   | machine code (and the Multiboot header) |
| `.rodata` | read-only data such as string literals  |
| `.data`   | variables with a starting value         |
| `.bss`    | variables that start as zero            |

`ENTRY(_start)` tells the linker which symbol is the entry point.

## 5. src/kernel.c - the kernel

The file reads top to bottom, from the lowest level (talking to hardware) up to the shell.

### 5.1 Ports: talking to hardware

The CPU can talk to devices in two ways. One is **memory-mapped I/O**: some addresses are not RAM but a device (the screen, below). The other is **port I/O**: a separate set of numbered ports reached with the special instructions `in` and `out`.

C has no way to say `out`, so `outb` and `inb` use **inline assembly**: a little assembly inside C. Roughly, `outb(port, value)` sends one byte to a port, and `inb(port)` reads one byte from a port. The `volatile` keyword tells the compiler not to remove or reorder the instruction, because it has an effect the compiler cannot see.

### 5.2 The serial port

A serial port (UART) sends text one byte at a time over a wire. In QEMU and in our CI it is how we capture output without a screen. The first serial port, COM1, lives at ports 0x3F8 to 0x3FF. Each port in that range is a register:

- writing to `0x3F8` sends a byte
- reading `0x3FD` (the line status) tells us two things: bit 5 means the port is ready to send, and bit 0 means a byte has arrived

`serial_init` configures speed and format, then runs a **loopback self-test**: it sends a byte to itself and checks that it comes back. On a PC with no serial port the test fails, and we turn serial off instead of waiting on a device that isn't there.

### 5.3 The screen

In text mode, the screen is a grid of 80 columns by 25 rows. Its contents are memory-mapped at address `0xB8000`. Each cell is **two bytes**:

- low byte: the character (ASCII code)
- high byte: the colors. The lower 4 bits are the text color, the upper 4 bits are the background

So `vga_entry('A', 0x0F)` builds the value `0x0F41`: character `0x41` ('A') in white (`0xF`) on black (`0x0`). Writing that value to the cell's address puts an A on the screen. There is no function call involved. You just write to memory.

Cell number = `row * 80 + column`, which you can see all over `kernel.c`. The colors we use: `0x07` light grey, `0x0A` light green, `0x0B` light cyan, `0x0C` light red, `0x0F` white.

`term_putc` is the heart of the console. It handles one character at a time:

- newline: go to column 0 of the next row
- backspace: step back one cell and blank it
- anything else: write the character and move right (wrapping at the end of the row)

If the cursor falls off the bottom, `scroll` copies every row up by one and clears the last row. `cursor_update` moves the blinking hardware cursor by writing the position to two registers behind ports `0x3D4` and `0x3D5`. Every character is also sent to the serial port.

### 5.4 The keyboard

The keyboard controller gives us key events through two ports:

- port `0x64` is the status. Bit 0 set means a byte is waiting
- port `0x60` is the data. Reading it gives that byte

What comes out is not ASCII. It is a **scancode**, a number for the physical key. Pressing a key sends its scancode. Releasing it sends the same number with the top bit set (`+ 0x80`). That is why the code skips values with bit 7 set: we only care about presses.

`keymap` is a lookup table: scancode in, character out. `keymap_shift` is the same table for when Shift is held. Shift itself is tracked with a `shift` variable: its scancodes (`0x2A`, `0x36`) set it, and their release codes (`0xAA`, `0xB6`) clear it.

`getc_blocking` waits for a character by checking serial and the keyboard over and over. This is called **polling**. It works, but the CPU spends all its time asking. Phase 1 replaces it with **interrupts**: the hardware taps the CPU on the shoulder only when a key is pressed.

### 5.5 The shell

- `readline` collects typed characters into a buffer until Enter, handling backspace and echoing characters to the screen
- `shell_exec` splits the line into a command and its arguments, then compares the command to each known name
- `streq` is our own string comparison. The standard library's `strcmp` does not exist here, so we wrote it

A command like `help` is just a function call. Adding a command means writing a `cmd_something` function and adding one `else if (streq(line, "something"))` line.

`reboot` writes `0xFE` to the keyboard controller's command port. That makes the controller pulse the CPU's reset line, a classic PC trick.

### 5.6 kernel_main

It stores what GRUB gave us, starts serial, clears the screen, prints the banner, then loops forever: print the prompt, read a line, run it. An OS kernel never exits. If it did, there would be nothing left to run.

## 6. The build system

The compile flags in the `Makefile` are all about one thing: there is no operating system underneath.

| Flag | Why |
|------|-----|
| `-m32` | build 32-bit code |
| `-ffreestanding` | no standard library is available |
| `-fno-builtin` | don't assume `memcpy`, `strlen` and friends exist |
| `-fno-stack-protector` | the stack protector needs OS support |
| `-fno-pic -fno-pie` | normal fixed-address code, not relocatable code |
| `-fno-tree-loop-distribute-patterns` | stops GCC turning our loops into calls to a `memset` we don't have |

The steps are: assemble `boot.s`, compile `kernel.c`, link both with `linker.ld` into `build/slateos.bin`. `make iso` then packs the kernel and `grub.cfg` into a bootable disk image with `grub-mkrescue`.

The Makefile starts with `.RECIPEPREFIX = >`. Normally recipe lines must start with a Tab character, which is easy to get wrong when editing on a phone. This setting lets them start with `>` instead.

**CI** (`.github/workflows/build.yml`) is a robot that, on every push, builds the kernel, checks the Multiboot header with `grub-file`, boots the kernel in QEMU for a few seconds, and checks that the text `SlateOS 0.0.1` appeared on the serial port. If you break the boot, the check turns red.

## 7. Cheat sheet

| Term | Meaning |
|------|---------|
| Bootloader | program that loads the kernel (GRUB) |
| Kernel | the core of the OS |
| Register | a tiny, very fast storage slot inside the CPU (`EAX`, `ESP`, ...) |
| Stack | memory for local variables and return addresses, grows downward |
| Port I/O | `in`/`out` instructions to numbered device registers |
| Memory-mapped I/O | a device that appears as ordinary memory addresses |
| Scancode | number a keyboard sends for a key press or release |
| Polling | repeatedly asking a device if it has something |
| Interrupt | a device telling the CPU it needs attention (phase 1) |
| Linker script | file that decides where code and data go in memory |
| Freestanding | code that runs without an OS or standard library |

## 8. Try it yourself

Small changes, in rough order of difficulty. Build with `make` and run with `make run-headless` after each one.

1. Change the prompt text from `slate> ` to something else.
2. Change the banner color.
3. Add a command `hello` that prints a greeting.
4. Make `help` print one more line.
5. Add an `alias` so `cls` also clears the screen.
6. Write a `term_hex` function that prints a number in hexadecimal, and use it in a new `magic` command that shows the Multiboot magic number.
7. Add a command `color` that takes a color number and changes the text color.
8. Add command history so the up arrow brings back the last line (you will need extended scancodes).

When something goes wrong, read the compiler errors from the top: the first one is usually the real one.

## 9. What to learn, in order

You can follow the code above without knowing everything. To write your own OS, learn these in this order. Don't rush: each stage makes the next one far easier.

**Stage A - Programming basics in C**

- variables, functions, loops, arrays, structs
- **pointers** and memory (what an address is, the stack versus the heap). This is the big one: OS code is mostly pointers
- bit operations (`&`, `|`, `^`, `<<`, `>>`) and hexadecimal. Hardware is full of bit flags
- Goal: write a linked list, a small text parser and a tiny memory allocator in C

**Stage B - How a computer works**

- binary and hex, how numbers and text are stored
- what a CPU does: registers, memory, the stack, call and return
- enough x86 assembly to read it: `mov`, `push`, `pop`, `call`, `ret`, `jmp`, `in`, `out`
- Goal: read `src/boot.s` and explain every line

**Stage C - Operating system ideas**

- processes and scheduling, virtual memory and paging, interrupts, system calls
- filesystems
- Goal: explain in your own words what happens between pressing a key and a letter appearing

## 10. Writing your own OS from scratch

When you are ready, build one yourself instead of only reading this one. Retype the code instead of pasting it. You learn far more that way.

**Tools:** `gcc`, `nasm`, `make`, `qemu-system-i386`, `gdb`, `git`. A GitHub Codespace has everything after the dev container installs it.

**Step 1 - A boot sector (real mode).** When a PC boots from a disk, the BIOS loads the first 512 bytes and runs them if they end with the bytes `0x55 0xAA`. Write a program that prints a message:

```nasm
[org 0x7c00]

xor ax, ax
mov ds, ax
mov si, msg

print:
    lodsb            ; load next character into AL
    or al, al        ; is it zero (end of string)?
    jz done
    mov ah, 0x0e     ; BIOS teletype function
    int 0x10         ; call the BIOS to print AL
    jmp print

done:
    cli
    hlt
    jmp done

msg db "Hello from my OS", 0

times 510-($-$$) db 0
dw 0xAA55
```

```sh
nasm -f bin boot.asm -o boot.bin
qemu-system-i386 -drive format=raw,file=boot.bin
```

You learn: what the BIOS does, the 512-byte limit, the boot signature, and CPU registers.

**Step 2 - A kernel in C.** Use GRUB and Multiboot like SlateOS does. Get a message on screen by writing to `0xB8000`. This is stage 0. The OSDev wiki page called Bare Bones walks through it.

**Step 3 - GDT, IDT and interrupts.** Set up the descriptor tables, handle CPU exceptions, remap the interrupt controller (PIC), then use the timer and keyboard through interrupts instead of polling.

**Step 4 - Memory.** Read the memory map from the bootloader, write a physical page allocator, turn on paging, build a heap (`kmalloc` and `kfree`).

**Step 5 - Multitasking.** Switch between tasks (a context switch saves one task's registers and loads another's), then add a scheduler.

**Step 6 - User mode and system calls.** Run programs with limited privileges, and let them ask the kernel for services.

**Step 7 - Storage and files.** Start with a ramdisk, add a filesystem layer, then a real disk driver.

**Step 8 - Graphics and a desktop.** Switch to a framebuffer, draw pixels and text, add a mouse, then a window manager.

This is the same path as `docs/ROADMAP.md`. SlateOS is one worked example of it.

**Debugging tips**

- Print to the serial port a lot. It is the easiest debug output.
- Use GDB: run `qemu-system-i386 -kernel build/slateos.bin -s -S`, then in another terminal run `gdb build/slateos.bin` and type `target remote :1234`. You can step through your kernel.
- Add `-no-reboot -no-shutdown -d int` to QEMU to see what happened when the machine resets. A **triple fault** (an error inside the error handler) makes the CPU reset with no message, so that log is often the only clue.
- Change one thing at a time and commit often.

## 11. Where to learn more

Search for these by name:

- **OSDev Wiki** (wiki.osdev.org): the main reference for hobby OS developers. Start with Bare Bones, then GDT, Interrupts, Paging
- **Operating Systems: Three Easy Pieces** (free book online): the best plain-language explanation of OS ideas
- **The C Programming Language** by Kernighan and Ritchie, or Beej's Guide to C (free): learning C
- **Nand2Tetris** (free course): build a computer from logic gates up, great for Stage B
- **Computer Systems: A Programmer's Perspective**: how code becomes machine code and runs
- **xv6** (a small teaching OS from MIT, with a free book): a complete small Unix-like kernel to read
- **Writing an OS in Rust** by Philipp Oppermann: a clear tutorial series, even if you stay with C

A realistic expectation: a small console OS that boots and runs a shell is a few weeks of focused learning. A real multitasking OS with files is months. A desktop is a big project. Each small step that works is a win.
