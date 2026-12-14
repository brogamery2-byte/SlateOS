# How fork, exec and wait work (phase 2, part 4)

This page explains how a SlateOS program starts another program. The code is in `src/process.c`, `src/task.c` and `fork_return` in `src/switch.s`, and the library side is `user/libc/process.c`. Read [PROCESSES.md](PROCESSES.md), [ADDRESS_SPACES.md](ADDRESS_SPACES.md) and [FILESYSTEM.md](FILESYSTEM.md) first.

## Why two steps?

Until now only the kernel could start a program (`user_run`). Unix has a different, elegant idea that two small calls do the job together:

- **fork** makes an exact copy of the running process. Afterwards there are two processes running the same code from the same place. The only difference is the result of `fork`: the parent gets the child's process id, and the child gets 0
- **exec** replaces the program inside the running process with a different one. The process keeps its id and its open files

```c
int pid = fork();
if (pid == 0) {
    exec("/bin/echo", "hello");   /* the child becomes echo */
    exit(127);                    /* only reached if exec failed */
}
waitpid(pid, &status, 0);         /* the parent waits for the child to end */
```

Why not one call that starts a program? Because between `fork` and `exec` the child can change things that exec keeps, like which files it has open. That is how a shell sends the output of a program into a file or a pipe. SlateOS also has `spawn(path, args)`, which is just `fork` followed by `exec` for the common case.

## fork

`process_fork` does three things, in the kernel, while the parent is inside its `fork` system call:

1. **Copy the address space** (`aspace_clone`). For every user page of the parent it takes a new frame, copies the 4 KiB into it and maps it at the same address in a new page directory. The kernel part is shared as always. After this the child has its own code, data, heap and stack, all with the same contents. This is a full copy. Real systems use *copy on write*: both processes share the pages until one of them writes, and only then the page is copied. That is faster but needs the page fault handler to take part
2. **Copy the registers.** When the parent entered the kernel, its registers were saved in a `struct regs` on its kernel stack (see `regs.h`). The child needs to start with exactly these, so they are copied into a block of heap memory
3. **Create a task** for the child, with its new address space. The child also gets the parent's open files, its heap end and its name, and the parent's id is recorded as its parent

The child's task starts in `fork_child_entry`, which takes a copy of the saved registers onto its own stack and calls `fork_return` (in `switch.s`). That small piece of assembly builds the five-value frame that `iret` needs (`ss`, `esp`, `eflags`, `cs`, `eip`) from the saved registers, loads the other registers, sets `eax` to **0** and executes `iret`. The CPU lands in ring 3 right after the `int $0x80` of the `fork` call, in the child's copy of the memory. From the program's point of view, `fork` has just returned, with 0.

The parent's `fork` returns the child's id the ordinary way, in `eax`.

## Open files after a fork

The child's file descriptors point at the **same** open files as the parent's. That includes the position in each file. If the child writes six bytes and the parent then writes more, the parent's bytes land after the child's. `forktest` checks exactly this.

There is one catch: a file must only really be closed when **all** the descriptors that point at it are closed. If the child closed the file and the kernel closed it for real, the parent would suddenly have a broken descriptor. So each VFS handle has a **reference count** (in `fsys.c`): opening sets it to 1, a fork adds one for every inherited descriptor, and closing takes one away. When it reaches 0 the file is closed.

## exec

`process_exec` replaces the program, in this order:

1. copy the path and the arguments out of the user's memory into the kernel. They are about to disappear
2. read the new program's file and check it with `elf_check`. **If anything is wrong, return -1 now**, with the old program untouched. That is why a failed `exec` can simply carry on
3. *point of no return*: free all the process's user memory (`aspace_clear_user`) and build the new program in the same address space: the ELF segments, a fresh stack and the arguments (the same `user_build_image` that starts programs)
4. reset the heap, rename the task, and **rewrite the saved registers**: `eip` is the new entry point, `useresp` the new stack, everything else zero

Step 4 is the neat trick. A system call returns to user mode through those saved registers, so changing them changes where it returns to. The `exec` call never comes back to the old code. It "returns" into the first instruction of the new program.

The process id, the open files and its parent stay as they were.

## wait, exit codes and zombies

When a child ends, its parent usually wants to know how it went. The exit code has to be kept somewhere, but the child's memory is already gone. So a finished process goes through these states (`task.h`):

```
  running --exit--> dead --task_reap--> zombie --parent calls waitpid--> slot is free
                                          (only if a parent is still around)
```

- **dead**: it has stopped running, but its kernel stack and memory are still allocated (a task can't free the stack it stands on)
- **zombie**: someone else has freed all that. Only its entry in the task table is left, holding the **exit code**, until the parent collects it. `ps` shows it as `zombie`
- a process whose parent is gone or was started by the kernel skips the zombie state and is freed right away

`waitpid(pid, &status, options)`:

- `pid` is the child to wait for, or -1 for any child
- if a matching child has ended, it returns its id and stores the exit code. The zombie is gone for good
- if there are matching children but none has ended, it waits (sleeping, so everything else keeps running)
- with `WNOHANG` it does not wait and returns 0 instead
- if there are no such children at all, it returns -1

If a **parent ends before its children**, the children become orphans: their parent is cleared, so when they end nobody needs to collect them, and zombies that were waiting for that parent are freed.

Exit codes: a program's `exit(n)` or `return n` from `main` gives `n`. A program that crashed gets 139, and one that was killed with `kill` gets 137, the numbers Unix uses too.

## The shell as a program

`user/sh.c` is a real shell written as an ordinary program, using only what is on this page: read a line (`read_line`), split it, `spawn` the program and `waitpid` for it. With a trailing `&` it doesn't wait, and before each prompt it collects finished background programs with `waitpid(-1, ..., WNOHANG)`. Start it from the kernel's shell by typing `sh`, and leave it with `exit`. That is a shell inside a shell. The kernel's built-in shell will shrink as more of its job moves into programs like this one.

## Tests

`forktest` runs at boot and checks:

- `wait` with no children returns -1
- the child gets 0, the parent gets the child's id, the exit code arrives (7)
- a global variable changed in the child does not change in the parent, and the same for memory from `malloc`
- `exec` turns the child into `echo` (you can see `from exec` in the boot log)
- `exec` of a missing file, or of a file that is not a program, returns -1 and the program carries on
- `spawn` starts three programs at once and `wait` collects all three, and then reports no more children
- a child that ended long before the parent waits still delivers its exit code (a zombie)
- `WNOHANG` returns 0 for a child that is still running
- a file opened before the fork is shared, with one position, and a close in the child does not close it for the parent

The boot test as a whole also checks that no memory is left over.

## Limitations

- `fork` copies all the memory. That is slow for big programs and wastes RAM. Copy on write is the fix
- `exec` takes the arguments as one string (`"a b c"`) and not as a list. There is no environment either
- There are no **signals**, so a parent can't ask a child to stop. The shell's `kill` works on any task, but a program can't do it yet
- No **pipes** and no way to redirect a child's output (`>`). Both need only small additions: a pipe is a buffer shared by two descriptors, and redirection is `dup2` between `fork` and `exec`
- At most 16 tasks at a time, zombies included

## Try it

```
slate> sh
sh: a shell that is a program. Type a program name, help or exit.
sh> ls /bin
sh> echo hello from a child
sh> counter &
sh> ls /
sh> exit
```

## Exercises

1. Write a program that forks three children, each printing its own id, and waits for all of them. In what order do the lines appear? Run it a few times
2. Make a child that never ends (`for (;;) {}`), start it with `counter &`-style spawning from `sh`, then `ps` to see it and `kill` it. What does `sh` print about it afterwards?
3. Look at `ps` right after a child exits and before its parent waits. Do you see a zombie? (Use a parent that sleeps first)
4. Add a `getppid` system call that returns the parent's process id
5. Add a `dup2(old, new)` system call and use it between `fork` and `exec` to make the child's output go into a file, the way `>` works
6. Harder: add `pipe()`: a kernel buffer with a read end and a write end as two descriptors. Then `ls | wc` is two spawned programs with a pipe between them
7. Harder: make `fork` use copy on write. Map the shared pages read-only in both processes, and in the page fault handler copy the page when somebody writes to it

## What comes next

Pipes and redirection, then a file system on the disk so that files survive a reboot. After that the Slate Toolbox programs can be chained together from the shell.
