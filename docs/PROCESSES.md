# How tasks and the scheduler work (phase 2, part 1)

This page explains `src/task.c` and `src/switch.s`. Read [HOWWORK.md](../HOWWORK.md), [PHASE1.md](PHASE1.md) (interrupts) and [MEMORY.md](MEMORY.md) first.

## The idea

A CPU core runs one instruction stream at a time. An operating system makes it look like many things run at once by **switching** between them very quickly. Each thing that takes turns is a **task**.

A task needs very little of its own:

- a **stack**, because function calls and local variables live there
- a **saved stack pointer**, so we can resume it later
- some bookkeeping: a name, an ID, a state

Everything else (the code, the heap, the screen) is shared. In SlateOS the tasks are so far **kernel threads**: they run in ring 0 and share all memory. Phase 2 will add real **processes** that run in user mode with their own address spaces.

## Task states

| State | Meaning |
|-------|---------|
| `ready` | can run, waiting for its turn |
| `running` | has the CPU right now (only one task at a time) |
| `sleeping` | waiting for time to pass (`task_sleep`) |
| `dead` | finished, waiting for its stack to be freed |
| `unused` | an empty slot in the task table |

The tasks live in a fixed table of 16 slots (`tasks[]`). A fixed table is simple: no allocation, and finding a free slot is a loop.

## The context switch

Switching tasks means: stop running A, start running B, and later continue A exactly where it stopped. The CPU state that matters is the registers. The C compiler already assumes that a function call preserves `ebx`, `esi`, `edi` and `ebp`, and the call itself saved the return address on the stack. So a switch only has to:

1. push `ebp`, `ebx`, `esi`, `edi` onto A's stack
2. save A's stack pointer in A's task record
3. load B's saved stack pointer into `esp`
4. pop `edi`, `esi`, `ebx`, `ebp` from B's stack
5. `ret`

That is all of `switch_context` in `src/switch.s`. Step 3 is the whole trick: the moment `esp` changes, we are on B's stack, and the `ret` returns to whatever address B's stack holds. For a task that ran before, that is the place inside `schedule()` where it was switched out. From B's point of view, `switch_context` simply returned.

### Starting a brand new task

A new task has never been switched out, so there is nothing to return to. `task_create` fakes it: it writes onto the new stack what `switch_context` would have saved, so that the first switch to it "returns" into a helper called `task_trampoline`. From the top of the stack downward it places:

```
return address  = task_trampoline
ebp             = 0
ebx             = the function the task should run
esi             = the argument for that function
edi             = 0
```

The trampoline is a few instructions: turn interrupts on (`sti`), call `ebx(esi)`, and if that function ever returns, call `task_exit`. That is why a task function can simply `return` to finish.

## The scheduler

`schedule()` picks who runs next. SlateOS uses **round robin**: look at the tasks after the current one in the table, wrapping around, and take the first that is `ready`. Everyone gets an equal turn.

It also does two housekeeping jobs first: it wakes sleeping tasks whose time has come, and it marks the current task `ready` again (unless the task put itself to sleep or died).

The **idle task** is a task that does nothing but `hlt` in a loop. It only runs when no other task is ready. Without it, the scheduler could end up with nobody to run.

## Preemption

Tasks don't have to ask for a switch: the timer interrupt does it. Every 10 ms `timer_irq` calls `sched_tick`, which calls `schedule()`. This is **preemptive** multitasking: a task that never gives up the CPU (try `spawn spin`) still can't hog it, and the shell stays responsive.

The opposite is **cooperative** multitasking, where a task must call `task_yield` itself. Both exist here: `task_yield` and `task_sleep` give up the CPU voluntarily.

A subtle point: the switch happens in the middle of an interrupt handler. Each task's stack therefore holds its own interrupt frame, and each task later resumes by returning through that frame and executing `iret`. Nothing special is needed. Switching stacks is enough.

### Two details that bite

- **Acknowledge the interrupt first.** The PIC won't send the next timer interrupt until the CPU says it is done (the EOI). The old code sent it after the handler. But a handler that switches tasks may not return for a long time, so the EOI would be delayed and timer ticks would stop. `isr_handler` now sends the EOI before calling the handler
- **New tasks start with interrupts off.** They begin inside the scheduler, which runs with interrupts disabled. That is why `task_trampoline` runs `sti` first. A task that never enabled interrupts would never be preempted

## Critical sections: `irq_save` and `irq_restore`

What if the timer interrupt switches tasks in the middle of `task_create`, while it is halfway through changing the task table? The next task could see a half-written table.

Code that must not be interrupted turns interrupts off for a short while. `irq_save()` does that and returns the old flags, and `irq_restore(flags)` puts them back as they were, so it also works when called from code that already had interrupts off. Such a protected piece of code is a **critical section**. You will see them in `task.c` around every access to the task table.

**Known limitation:** the kernel heap (`kmalloc` and `kfree`) is not protected by itself. Two tasks inside `kmalloc` at once would corrupt it. For now every caller does it from inside a critical section (`task_create`, `task_reap` and the `memtest` command). Making the heap safe on its own is on the roadmap.

## Sleeping, exiting and cleaning up

- **`task_sleep(ms)`** sets a wake-up time, marks the task `sleeping` and calls `schedule()`. The scheduler wakes it once the timer has reached that time
- **`task_exit`** marks the task `dead` and switches away for good
- **`task_reap`** frees the stacks of dead tasks. It has to be done by somebody else, because a task can't free the stack it is still standing on. The shell calls it before every prompt
- **`task_kill(id)`** marks another task dead. It refuses to kill the shell or the idle task

## Try it in the shell

```
ps            list the tasks (the first two are the shell and idle)
spawn worker  start a task that counts ten times a second
spawn spin    start a task that counts as fast as it can
ps            watch the WORK column grow
kill 3        stop task 3
```

In `ps`, `CPU` is how many timer ticks each task has run. With a `spin` task running, notice that the shell is still responsive, and that `spin` shows a lot of ticks while `worker` shows few. `worker` sleeps most of the time.

## The boot self-test

At boot the kernel starts two spinning tasks, waits 30 ticks, checks that both made progress, then kills and cleans them up. That proves the whole path: a new task starts, gets preempted, other tasks run, and the shell gets control back. CI checks for the `scheduler self-test passed` line.

## Exercises

1. Run `spawn spin` three times and compare their `CPU` columns in `ps`. Are they equal?
2. Change the time slice: make `sched_tick` switch only every second tick. What changes in `ps`?
3. Write a new task function that counts to 10 and returns. Spawn it and watch what `ps` shows afterwards.
4. Add a `sleep` command to the shell that tests `task_sleep`.
5. Add a **priority** field to the task and make `schedule()` prefer higher priorities.
6. Harder: make the shell command `spawn` accept a name for the new task.
7. Harder: add a task that prints a character to a corner of the screen once a second (careful: the console is not protected against task switches yet).

## What comes next

The rest of phase 2:

- **System calls and user mode.** Run code in ring 3 with limited rights. It asks the kernel for services through a software interrupt
- **A loader for programs.** Read an ELF executable and run it as a process
- **A small C library** so programs can print and allocate memory

These are what the Slate Toolbox needs in order to run on SlateOS.
