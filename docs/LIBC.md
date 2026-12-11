# The C library

This page explains the small C library that SlateOS programs use. It lives in `user/libc/`. Read [USERMODE.md](USERMODE.md) and [ELF.md](ELF.md) first. Files are covered in [FILESYSTEM.md](FILESYSTEM.md).

## Why a C library?

The only way a user program can do anything is through system calls: raw instructions with numbers in registers. Nobody wants to write `int $0x80` every time they print a number. The **C library** (libc) is the layer in between. It gives programs the functions every C programmer knows (`printf`, `malloc`, `strlen`, `fopen`...) and implements them with a few system calls underneath.

```
  your program         calc.c, hello.c, ls.c, a future  zip  or  find
       |
  C library            printf, malloc, strcmp, fopen ...   user/libc/
       |
  system calls         write, sbrk, open, read, ...        int $0x80
       |
  kernel
```

The kernel's own code can't use this library: the kernel has no system calls to call. That's why the kernel has its own `kprintf`, `kmalloc` and `kstring.c`.

## What is in it

| File | Header | Provides |
|------|--------|----------|
| `string.c` | `<string.h>` | `memcpy`, `memmove`, `memset`, `memcmp`, `strlen`, `strcmp`, `strncmp`, `strcpy`, `strncpy`, `strcat`, `strchr`, `strrchr`, `strstr` |
| `stdio.c` | `<stdio.h>` | `printf`, `fprintf`, `snprintf`, `sprintf`, `vprintf`, `vfprintf`, `vsnprintf`, `puts`, `putchar`, `getchar`, and `read_line` |
| `file.c` | `<stdio.h>` | `fopen`, `fclose`, `fread`, `fwrite`, `fgetc`, `fputc`, `fgets`, `fputs`, `feof`, `ferror`, `remove` |
| `file.c` | `<fcntl.h>`, `<unistd.h>` | `open`, `read`, `write`, `close`, `lseek`, `unlink` |
| `file.c` | `<sys/stat.h>`, `<dirent.h>` | `stat`, `mkdir`, `opendir`, `readdir`, `closedir` |
| `stdlib.c` | `<stdlib.h>` | `malloc`, `free`, `calloc`, `realloc`, `atoi`, `abs`, `qsort`, `rand`, `srand`, `exit` |
| (header only) | `<ctype.h>` | `isdigit`, `isalpha`, `isspace`, `toupper`, ... |
| `syscalls.c` | `<slateos.h>` | `getpid`, `msleep`, `uptime_ms`, `yield`, `sbrk` |
| `crt0.s` | | program startup |

`usys.h` (in `user/`) is the lowest layer: one tiny wrapper per system call. Only the library itself uses it.

## Starting a program: crt0

When the kernel jumps to a program, no `main` has been called. `crt0.s` ("C runtime zero") is the code that is really run first, at the ELF entry point `_start`. It:

1. reads `argc` and `argv` from the stack
2. calls `main(argc, argv)`
3. calls `exit` with the value `main` returned

That is why a program can simply `return 0;` from `main`: the return value ends up as the exit code.

### Command line arguments

The kernel puts the arguments on the new program's stack before it starts it (`build_args` in `src/user.c`), in the same layout Unix uses:

```
  higher addresses   "beta\0"  "alpha\0"  "echo\0"      the strings
                     NULL                              end of argv
                     pointer to "beta"                 argv[2]
                     pointer to "alpha"                argv[1]
                     pointer to "echo"                 argv[0]
  stack pointer ->   3                                 argc
```

Try it: `echo` as a program (not the shell's built-in) is run with `run echo hello world`. Up to 8 arguments, each cut off at 63 characters.

## printf

`printf` is built on one function, `vformat`, which walks the format string, handles `%d %u %x %X %p %c %s %%` (with a width, and the flags `-` and `0`), and calls a "put one character" function for every character. It doesn't know where the characters go.

- `printf` and `fprintf` give it a function that collects characters in a 512-byte buffer, then sends the buffer with **one** `write` system call to the right file descriptor (1 for the console, or the file's own)
- `snprintf` gives it a function that stores characters into your string, and stops at the size you gave

The single `write` has a nice side effect: a whole line comes out in one piece, even when several programs print at the same time.

`snprintf` returns how long the text *would* have been, as the C standard says, and always ends the string. That's what makes it safe: it never writes past the buffer.

## Files

`fopen` and its friends are thin layers over the file system calls:

- `open`, `read`, `write`, `close`, `lseek` work on **file descriptors**, small numbers that belong to the process. 0 is the keyboard, 1 and 2 are the console
- `FILE` is a file descriptor plus a 512-byte read buffer, so `fgets` doesn't need a system call for every character
- `fopen` modes: `"r"` reads, `"w"` writes and empties the file, `"a"` appends, and a `+` allows both (don't mix reading and writing on the same `FILE`)
- `opendir` opens a directory like a file, and `readdir` asks the kernel for entry number 0, 1, 2... until there are no more

The functions return -1 or NULL on any error. There is no `errno` yet.

## malloc and sbrk

A program needs memory whose size it only knows while running. The kernel gives each process a **heap** area, a stretch of address space starting at `0x40200000`. The end of the heap is called the **program break**. The `sbrk(n)` system call moves it up by `n` bytes and returns where it was. When the break passes a page boundary, the kernel maps fresh zeroed pages (`user_sbrk` in `src/user.c`). `sbrk(0)` just tells you where the break is.

`malloc` sits on top of that, with exactly the design of the kernel's heap (see [MEMORY.md](MEMORY.md)):

- every block has a 16-byte header: a magic number, the size, a free flag and a link to the next block
- `malloc` takes the first free block that is big enough and **splits** it if it is much bigger than needed
- if there is none, it asks the kernel for more with `sbrk`, in whole pages
- `free` marks the block free and **merges** neighbouring free blocks
- `calloc` checks that `count * size` doesn't overflow, then zeroes the memory. `realloc` makes a new block, copies and frees the old one

The library's `malloc` never gives memory back to the kernel (the break only moves up), but freed memory is reused. The self-test checks that.

## Reading the keyboard

`getchar` is a system call: the kernel waits until a key arrives. While a program waits, the kernel puts it to sleep for 10 ms at a time, so everything else keeps running. Reading file descriptor 0 with `read` does the same, one character per call.

`read_line` (a SlateOS extra) builds on `getchar`: it reads a line, shows the characters as they are typed and lets you fix mistakes with backspace. There is no terminal driver yet that does this for you, which is why the program has to do the echoing itself.

Try `calc`, then type `12 * 3`. Quit with `quit`.

## Building a program with the library

The Makefile does this for every name in `USER_PROGS`:

1. compile the library files once (`build/libc/*.o`)
2. compile `user/NAME.c`
3. link `crt0.o`, the program and the library together with `user/user.ld` into `build/NAME.elf`
4. copy it into the initial ramdisk as `/bin/NAME`

To add a program: put `user/myprog.c` with a `main` in place and add the name to `USER_PROGS` in the Makefile. That is all. Then type `myprog` in the shell.

## The self-tests

`libctest` runs at boot (with the arguments `alpha beta`) and checks the library from the inside: the arguments, every string function (including overlapping `memmove`), the printf formats, `snprintf` cutting a long text short, sorting, `rand`, `malloc`, `calloc`, `realloc`, a 300 KiB allocation that makes the heap grow through `sbrk`, and that freed memory is reused. It prints `libc self-test passed` and returns 0 if every check holds.

`filetest` does the same for files: reading from the ramdisk, writing, appending and reading back in `/tmp`, directories, `lseek`, and that the read-only ramdisk refuses writes. CI looks for both lines.

## Limitations

- No floating point in `printf`
- `malloc` is simple and slow for large heaps. It walks a list
- No `fork`, `exec` or `wait`: programs are started by the kernel's shell
- No `errno`, no current directory, no `fseek`
- The heap can grow to 6 MiB

## Exercises

1. Run `run echo a b c d e f g h i j`. How many arguments arrive?
2. Add `strdup` to `string.c` and `string.h` (use `malloc`), and test it in `libctest`.
3. Add `%o` (octal) to `vformat`.
4. Write a program `rev.c` that reverses its arguments, for example `rev abc` prints `cba`.
5. Write a program that allocates memory in a loop until `malloc` returns NULL and prints how much it got.
6. Add `fseek` and `ftell`. What has to happen to the read buffer when you seek?
7. Harder: write `head.c`, which prints the first 5 lines of a file.
8. Harder: make `free` return memory to the kernel when the top of the heap is free (this needs a negative `sbrk`).

## What comes next

Files that survive a reboot (a disk), and then the rest of the Slate Toolbox (`find`, `zip`, `unzip`) built on this library.
