# How address spaces work (phase 2, part 3)

This page explains how every user program in SlateOS gets its own private memory. Read [MEMORY.md](MEMORY.md) (paging) and [USERMODE.md](USERMODE.md) first. The code is in `src/mem.c`, `src/user.c` and `src/task.c`.

## The problem

In the first version of user mode all programs shared one set of page tables. Every program lived at `0x40000000`, so only one could exist at a time. Even if they had lived at different addresses, nothing would have stopped one program from reading or changing another's memory. The CPU can enforce that, using paging, as long as each program has its own page tables.

## The idea: one page directory per process

The page directory is the top-level table that decides what every virtual address means (see MEMORY.md). The CPU register `CR3` holds the physical address of the directory that is active right now. If you load a different directory into `CR3`, the same virtual address can point at a completely different frame.

An **address space** is just a page directory. The kernel has its own. Each user process gets one more.

Two processes can therefore both have their code at `0x40000000`, and each will see its own bytes there. The addresses are the same, and the frames behind them are different. Try this: `start counter` twice. Both print the same address for their variable, and each counts 101 to 105 on its own.

## The kernel has to be in every address space

When a program makes a system call or a timer interrupt arrives, the CPU jumps into kernel code **without changing `CR3`**. So kernel code, the kernel stacks and the heap must be mapped in every address space, otherwise the first interrupt would crash.

The usual solution, and the one SlateOS uses: when a new address space is created, **copy the kernel's directory entries** into it (`aspace_create`). A directory entry points to a page table, and tables are not copied, only pointed to. So all address spaces share the same page tables for the kernel half, and a change to a kernel mapping is visible everywhere at once. Those entries don't have the user flag, so user code still can't touch them.

A new directory therefore holds:

- copies of the kernel's entries (identity-mapped RAM, the heap). Shared, supervisor only
- empty slots for everything else, where the process's own pages will go

### A trap: kernel page tables that appear later

The copy is made once, when the address space is created. If the kernel later creates a **new** page table (say, the heap grows into a new 4 MiB area), older address spaces would not have that entry, and the kernel would crash when it touched the heap while running inside one of them.

The fix in `heap_init`: create all page tables for the whole heap range up front (`paging_reserve_tables`). After that the heap can grow by filling in entries of existing tables, which every address space already shares. The rule is: all kernel page tables must exist before the first process is created.

## Switching

The scheduler switches address space together with the task: `schedule()` calls `paging_switch(next->pagedir)` just before `switch_context`. Kernel threads have `pagedir = 0`, meaning the kernel's own space. Writing `CR3` also flushes the **TLB**, the CPU's cache of translations, so stale entries from the old space can't be used.

The code doing the switch keeps running without trouble, because it is mapped at the same place in every address space.

## Creating a process

`user_run` now does this:

1. `aspace_create`: a new directory containing the kernel's entries
2. for each page of the program and of the stack: take a fresh frame, fill it, and `aspace_map` it into the new space at the user address, with the user flag. The kernel can write into the frame directly through the identity map, whichever space is active
3. start a task for it and give the task the address space (`task_create_user(..., aspace)`)

The task starts in kernel mode, runs `enter_user_mode` and drops to ring 3 inside its own space.

## Destroying a process

When the task has exited or been killed, `task_reap` calls `aspace_destroy`. It goes through the directory and, for every entry **with the user flag**:

- frees every frame the page table points to (the program's memory)
- frees the page table itself

and finally frees the directory. Entries without the user flag are the shared kernel ones and are left alone. It makes sure the directory is not the active one before freeing it.

The boot self-test compares the number of free frames before and after the programs have run. If any frame leaked, CI fails.

## System calls and the active space

A system call runs on the calling process's kernel stack with that process's address space still active. So when the kernel checks a pointer from user mode (`user_range_ok`), it looks at the *active* page tables, which are the caller's own. A process can't trick the kernel into reading another process's memory by passing an address, because the other process's pages simply aren't mapped in the active space.

## What you can see

```
slate> start counter
slate> start counter
[pid 4] counter at 0x40000a38 = 101
[pid 5] counter at 0x40000a38 = 101
[pid 4] counter at 0x40000a38 = 102
[pid 5] counter at 0x40000a38 = 102
...
```

Both have the variable at the same address. If they shared memory, the second would show 102 right away and they would run up to 110. CI checks exactly that, on every build.

The output is also a good example of keeping a line together: `counter` builds each line in a buffer and prints it with one `write`, so two programs can't mix characters in the middle of a line. The kernel handles a whole system call with interrupts off.

## Limitations

- No sharing: processes can't share memory on purpose yet
- No `fork` and `exec`: programs are started by name from the kernel, not by other programs
- A process can't grow its memory yet: it has a fixed code size and a 16 KiB stack
- The kernel page tables must all exist before the first process is made (see above)

## Exercises

1. Run `start counter` three times in a row, then `ps`. All three have different task ids and the same address.
2. Run `start counter`, then `kill` it before it finishes, then `mem`. Is any memory missing?
3. Change the user program so the variable starts at a different value. Do both copies still behave independently?
4. Make a program that prints the address of a local variable (its stack). Is it the same in both processes?
5. Harder: add a system call that returns the number of free frames, and write a program that starts, waits and prints it again after another program has exited.
6. Harder: make the stack grow on demand: when a user program touches the page below its stack, the page fault handler maps a new page instead of killing it.

## What comes next

An **ELF loader**, so programs are real executables that live in files rather than raw bytes inside the kernel, then a small **C library**. After that the system calls can grow (reading the keyboard, opening files), which is what the Slate Toolbox needs.
