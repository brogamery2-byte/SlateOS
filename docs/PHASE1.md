# How interrupts work (phase 1)

This page explains what phase 1 added to SlateOS. Read [HOWWORK.md](../HOWWORK.md) first. It covers the boot process, the screen and the basics that this page builds on.

## Why interrupts?

In stage 0 the shell waited for a key by asking the keyboard "anything yet?" in a loop. That is **polling**. It burns the CPU doing nothing useful, and it can't do two things at once.

An **interrupt** flips this around. The hardware tells the CPU when something happens. The CPU pauses what it is doing, runs a small function called an **interrupt handler**, then carries on where it left off. Now the CPU can sleep (`hlt`) until something happens.

Interrupts also deliver **CPU exceptions**: when the CPU cannot continue (divide by zero, invalid instruction, bad memory access), it raises an interrupt with a number from 0 to 31. Without a handler, an exception makes the machine reset with no message. With one, we can show what went wrong.

## What got added

| Piece | File | Job |
|-------|------|-----|
| GDT | `src/kernel.c`, `gdt_flush` in `src/interrupt.s` | our own segment setup |
| IDT | `src/kernel.c` | table: interrupt number to handler function |
| Entry stubs | `src/interrupt.s` | save the CPU state, call C, restore, return |
| PIC | `src/kernel.c` | moves hardware interrupts out of the way of CPU exceptions |
| Timer | `src/kernel.c` | counts 100 ticks per second (IRQ0) |
| Keyboard IRQ | `src/kernel.c` | key presses arrive by interrupt (IRQ1) |

## 1. The GDT

The **Global Descriptor Table** describes memory **segments**. In modern 32-bit kernels segments are mostly a formality: we define one segment for code and one for data, both covering all 4 GiB (a **flat model**). The CPU still insists a GDT exists, and GRUB's own GDT is gone the moment we want to rely on it, so we set up our own.

Our table has three entries:

| Index | Selector | Meaning |
|-------|----------|---------|
| 0 | `0x00` | null entry (required, unused) |
| 1 | `0x08` | kernel code, 0 to 4 GiB |
| 2 | `0x10` | kernel data, 0 to 4 GiB |

A **selector** is the byte offset of an entry in the table. That is where `0x08` and `0x10` come from, and why `gdt_flush` loads `0x10` into the data segment registers and jumps with `0x08` for code. The jump is a **far jump** (`ljmp`), the only way to reload the code segment register.

Each entry is 8 bytes with its fields scattered around (the base address is split into three pieces, for historical reasons). `gdt_set` packs them. The struct is marked `packed` so the compiler adds no padding. The CPU expects the exact byte layout.

## 2. The IDT

The **Interrupt Descriptor Table** has 256 entries, one per interrupt number. Each entry says: when interrupt N happens, jump to this address, using this code segment. We fill in entries 0 to 47:

- **0 to 31**: CPU exceptions (divide error, invalid opcode, page fault, ...)
- **32 to 47**: hardware interrupts (IRQs) from the timer, keyboard and other devices

The flags byte `0x8E` means: present, ring 0 (kernel), 32-bit interrupt gate. An interrupt gate also turns interrupts off while the handler runs, so a handler is not interrupted by another interrupt.

## 3. The entry stubs (interrupt.s)

The CPU can't call a C function directly. When an interrupt fires it pushes a few values on the stack (the return address `eip`, the code segment `cs` and the flags `eflags`) and jumps to the address from the IDT. Our job is to turn that into a normal C call.

One small stub exists per interrupt number. It does only two things: make the stack look the same for every interrupt, then jump to the common code.

- Some exceptions push an **error code** and others don't. For the ones that don't, the stub pushes a fake `0`
- the stub pushes its own interrupt number

The shared `isr_common` then:

1. `pusha`: saves all general registers (the interrupted code must not notice anything happened)
2. `cld`: clears the direction flag, which C code expects
3. `push %esp` and `call isr_handler`: calls C with a pointer to everything saved so far
4. `popa`, skip the two pushed values, `iret`: restores the registers and returns to the interrupted code

On the C side, `struct regs` lists the fields in the same order they sit on the stack. This is why the order of pushes in assembly and the order of fields in the struct must match exactly.

The stubs are made with an assembler **macro** (`STUB`) so we don't write 48 near-identical copies. The macro also appends each stub's address to `isr_stub_table`, which `idt_init` reads to fill the IDT.

## 4. Handling an interrupt in C

`isr_handler` is the one C function every interrupt goes through:

- **vector below 32 (an exception)**: print a `KERNEL PANIC` screen with the exception name, error code and the address of the instruction that caused it, then halt. The `crash` command triggers one on purpose using the `ud2` instruction (always invalid)
- **vector 32 to 47 (an IRQ)**: call the handler registered for that IRQ, then tell the PIC we are done (**EOI**, end of interrupt). If we forget the EOI, the device never interrupts again

## 5. The PIC

Hardware devices don't talk to the CPU directly. They go through the **Programmable Interrupt Controller**, which has 16 inputs (IRQ 0 to 15) across two chips, a master and a slave.

The problem: by default the PIC sends IRQs 0 to 7 as interrupt numbers 8 to 15, which collide with CPU exceptions (8 is the double fault). So `pic_init` **remaps** them to 32 to 47. It does that by sending a fixed sequence of initialization bytes to the PIC's ports. It also sets the **mask**: only IRQ0 (timer) and IRQ1 (keyboard) are allowed through for now.

## 6. The timer

The **PIT** (Programmable Interval Timer) is a chip that counts down from a number and fires IRQ0 each time it reaches zero. It runs at 1,193,182 Hz. To get 100 interrupts per second we give it the divisor `1193182 / 100`. Each interrupt does `ticks++`.

Now the kernel has a clock: `uptime` shows `ticks / 100` seconds. It will also drive the scheduler in phase 2.

## 7. The keyboard

The keyboard IRQ handler reads the scancode (as in HOWWORK.md), turns it into a character and puts it in a small **ring buffer**: an array with a `head` index where the handler writes and a `tail` index where the shell reads. Both wrap around at the end of the array. The handler only moves `head` and the shell only moves `tail`, so they don't interfere. The variables are `volatile` because they change behind the compiler's back, inside an interrupt.

`getc_blocking` now checks the buffer and, when it is empty, runs `hlt` to sleep until the next interrupt. The timer wakes it 100 times a second, so serial input is still noticed.

One detail: `keyboard_init` first reads and drops any byte left in the keyboard controller. If one is stuck there, the controller never raises IRQ1 and the keyboard looks dead.

## 8. The boot sequence now

1. `serial_init`, clear the screen, print the banner
2. `gdt_init`: our own segments
3. `idt_init`: the interrupt table
4. `pic_init`: remap hardware interrupts
5. `timer_init`, `keyboard_init`: register the handlers
6. `sti`: turn interrupts on. Before this point the CPU ignored them
7. Wait for 10 timer ticks as a self-test. If interrupts were broken, boot would stop here
8. Start the shell

CI checks for those `[ok]` lines in the serial log, so a broken interrupt setup turns the build red.

## Try it

1. Run `uptime` a few times and compare with a clock.
2. Run `crash` and read the panic screen. Which instruction address is shown?
3. Change `TIMER_HZ` to 50 and see what `uptime` does.
4. Add a command `ticks` that prints just the raw tick count.
5. Make the panic screen also print the contents of `eax`.
6. Harder: use the timer to make a blinking character in the corner of the screen.
7. HOWWORK.md exercise 6 asks you to write a hex printer. Phase 1 needed one for the panic screen (`put_hex32`). Try writing yours before reading ours.

## Debugging

If the machine resets over and over, you have a **triple fault**: an exception happened, then the handler for it failed, then the handler for that failed too. Run QEMU with `-no-reboot -no-shutdown -d int` to log every interrupt and find the first bad one.

## What comes next

The second half of phase 1 adds memory management: a physical page allocator using the memory map from GRUB, paging and a kernel heap (`kmalloc`).
