# How user mode and system calls work (phase 2, part 2)

This page explains how SlateOS runs programs with limited rights. Read [PROCESSES.md](PROCESSES.md) first. The code is in `src/gdt.c`, `src/user.c`, `src/switch.s` and `src/interrupt.s`, and the programs themselves are in `user/`. How each program gets private memory is covered in [ADDRESS_SPACES.md](ADDRESS_SPACES.md), how program files are loaded in [ELF.md](ELF.md), the C library programs use in [LIBC.md](LIBC.md), and files in [FILESYSTEM.md](FILESYSTEM.md).

## Why user mode?

Until now every task was part of the kernel. Any task could write anywhere in memory, talk to any device or switch off interrupts. One buggy task could take the whole system down.

The CPU has a feature for this: **privilege levels**, called **rings**. x86 has four, and operating systems use two:

- **Ring 0** (kernel mode): can do anything
- **Ring 3** (user mode): can't run privileged instructions (`cli`, `hlt`, `in`, `out`, loading `cr3`...), and can only touch memory that is marked as user memory

A user program that breaks a rule triggers an exception, and the kernel decides what to do. SlateOS kills the program and keeps running. Try `evil`.

## The pieces

### 1. Segments for ring 3 (the GDT)

The code segment selector decides the ring the CPU runs at. We added two segments to the GDT, the same flat 4 GiB as the kernel ones but marked ring 3:

| Index | Selector | Use |
|-------|----------|-----|
| 1 | `0x08` | kernel code |
| 2 | `0x10` | kernel data |
| 3 | `0x18` (used as `0x1B`) | user code |
| 4 | `0x20` (used as `0x23`) | user data |
| 5 | `0x28` | the TSS |

The low two bits of a selector are the privilege level it is used at. That is why user code uses `0x1B` (`0x18 + 3`) and `0x23` (`0x20 + 3`).

### 2. The TSS: which stack to use when the kernel is entered

When an interrupt or a system call arrives while the CPU is in ring 3, it must not keep using the user's stack. The user could have pointed it anywhere. So the CPU switches to a stack the kernel prepared. It finds it in the **Task State Segment (TSS)**, in the field `esp0`.

The TSS has many fields from the days of hardware task switching. We use only `ss0` and `esp0`. And since every task has its own kernel stack, the scheduler sets `esp0` to the top of the next task's kernel stack at every task switch (`tss_set_kernel_stack`). `ltr` tells the CPU where the TSS is.

### 3. Getting into ring 3

The CPU only lowers its privilege through `iret`. So `enter_user_mode` fakes an interrupt return: it pushes the five values an interrupt would have saved (`ss`, `esp`, `eflags`, `cs`, `eip`) using user values, then runs `iret`. The CPU "returns" to the program's first instruction in ring 3, with its stack in user memory.

Every user program runs in a task of its own. The task starts as a normal kernel thread (`user_task_entry`) and its first act is to jump to ring 3, at the entry point the ELF file gave and with the stack pointer that has the program's arguments on it.

### 4. Leaving ring 3: system calls

A program can't call kernel functions: they live in memory it can't touch. The kernel offers a single controlled door. The program executes `int $0x80`, a software interrupt.

Vector 128 in the IDT is marked with privilege level 3 (flags `0xEE`), the only entry user code is allowed to trigger with `int`. Everything else is off limits to it, and trying causes a protection fault.

The convention:

| Register | Meaning |
|----------|---------|
| `eax` | system call number |
| `ebx`, `ecx`, `edx` | arguments |
| `eax` on return | result. Negative means an error |

The calls so far (`src/syscall.h`):

| Number | Name | Does |
|--------|------|------|
| 0 | `exit(code)` | ends the program |
| 1 | `write(fd, buf, len)` | writes to the console (fd 1, 2) or to a file |
| 2 | `getpid()` | the caller's task id |
| 3 | `sleep(ms)` | sleeps |
| 4 | `uptime()` | milliseconds since boot |
| 5 | `yield()` | gives up the time slice |
| 6 | `sbrk(n)` | moves the end of the program's heap |
| 7 | `getchar()` | waits for a key and returns it |
| 8 | `open(path, flags)` | opens a file, returns a descriptor |
| 9 | `read(fd, buf, len)` | reads from a file (fd 0: the keyboard) |
| 10 | `close(fd)` | closes a file |
| 11 | `lseek(fd, off, whence)` | moves the position in a file |
| 12 | `stat(path, &st)` | size, file or directory |
| 13 | `readdir(fd, i, &entry)` | lists a directory |
| 14 | `mkdir(path)` | makes a directory |
| 15 | `unlink(path)` | deletes a file or empty directory |

The kernel side is `syscall_handler` in `kernel.c`: a `switch` on `eax`. The file calls are handled in `src/fsys.c`.

### 5. Never trust the user

`write` receives a pointer from the program. What if it points into the kernel, or at memory that doesn't exist? Reading it would leak kernel data, or crash the kernel itself. So the kernel first checks that the whole range is **user memory that exists** (`user_range_ok`, which looks at the page tables), and the length is sane. Otherwise the call just returns an error. File names are copied out of user memory one page at a time (`user_copy_string`), with the same check.

This habit is one of the most important rules of kernel programming: everything that comes from user mode is hostile until checked.

### 6. Memory: the user flag

Every page table entry has a **user/supervisor** bit. If it is clear, only ring 0 can use the page. The kernel's identity mapping of RAM has it clear, so a user program can't read or write kernel memory. The user flag has to be set in the page directory entry as well as in the page table entry.

User programs live at `0x40000000` (code and data), with a 16 KiB stack ending at `0x40100000` and a heap starting at `0x40200000`. Each process has its own address space, so every program can use these same addresses without seeing the others. `user_run` creates the address space, lets the ELF loader fill it with the program, and adds a stack, all with `PAGE_USER`. When the program ends, `aspace_destroy` returns all of its frames, and its open files are closed. The boot self-test checks that nothing leaks. See [ADDRESS_SPACES.md](ADDRESS_SPACES.md) for the details.

### 7. Exceptions in user mode

When the CPU raises an exception, `isr_handler` checks the privilege level in the saved `cs` register. If the low two bits are 3, it came from user mode: the kernel prints what happened, ends the task and goes on. If it came from ring 0, it is a kernel bug and the kernel panics as before.

Try it:

```
slate> evil
evil: trying to read kernel memory...
[evil crashed: Page fault at eip 0x40000053, address 0x100000 (protection violation)]
The CPU stopped it. The kernel is fine and keeps running.
slate> hello
```

The fault is a **protection violation** because the kernel page exists but is not marked for users. If a program used an address that isn't mapped at all, it would say **page not present** instead.

### 8. Saving the segment registers

`isr_common` now also pushes and pops `ds`, `es`, `fs` and `gs`, and loads the kernel's data segments on entry. A user program has different values in them. Also, after an `iret` into ring 3 the CPU clears any data segment register that holds a kernel selector, so we must restore the user's own values before returning.

## How the programs are built and found

User programs are ordinary C files in `user/`, written with the C library, but they are not part of the kernel's code:

1. `gcc` compiles `user/hello.c` and links it with the startup code and the C library, using `user/user.ld`, which places everything starting at `0x40000000`
2. `strip` removes the symbols, leaving an ELF executable (`build/hello.elf`)
3. the Makefile copies it into the initial ramdisk as `/bin/hello`, and the ramdisk is embedded in the kernel
4. when you type `hello`, the shell asks `user_run` to read `/bin/hello` through the file system and hand it to the ELF loader

A program is a normal C file with a `main`. See [LIBC.md](LIBC.md) for what you can use, and how to add a program.

## Limitations

- Programs can't start other programs yet: there is no `fork`, `exec` or `wait`. Only the shell starts them
- Nothing is saved when the machine is switched off: the files are in RAM or inside the kernel

## Try it

```
hello          a normal program: prints, sleeps, exits
evil           tries to read kernel memory and gets stopped
run echo a b   a program with arguments
calc           an interactive program (type quit to leave)
counter &      start a program in the background (twice, to see two processes)
elfinfo hello  show the program's ELF header
spawn spin     start a busy task, then run hello: both run together
```

## Exercises

1. Write `user/count.c` that prints the numbers 1 to 5, one per second. Add it as described in LIBC.md.
2. Make `evil` do something else wrong: run the instruction `cli` (privileged), or write to address 0. What exception does each cause?
3. Add a system call `SYS_TICKS` that returns the raw tick count, and use it from a program.
4. Try a bad pointer: make a program call `write(1, (const char *)0x100000, 10)`. What does the kernel return, and why does it not crash?
5. Make `hello` print its own stack address. Is it near `0x40100000`?
6. Harder: add a `SYS_KILL` system call so a program can stop another one.

## What comes next

- **Files that survive a reboot**, with a disk driver and a disk file system
- **`fork`, `exec` and `wait`**, so programs can start programs, and a shell that is a program
- **The Slate Toolbox**, as programs built on the C library
