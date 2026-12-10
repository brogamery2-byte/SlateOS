# How the ELF loader works

This page explains how SlateOS turns a program file into a running process. The code is in `src/elf.c` and `src/user.c`. Read [USERMODE.md](USERMODE.md) and [ADDRESS_SPACES.md](ADDRESS_SPACES.md) first.

## What is ELF?

A compiled program is a file. Something has to read that file and put the right bytes in the right places in memory. For that, the OS and the compiler agree on a **file format**. On Linux, the BSDs and many other systems it is **ELF** (Executable and Linkable Format). SlateOS uses it too, so the same tools (`gcc`, `ld`, `readelf`) that build Linux programs build SlateOS programs.

Until now, user programs were *raw bytes*: the build stripped everything except the code, and the kernel copied the blob to `0x40000000`. That worked, but:

- there was nowhere to say how big the program's zero-filled data (the `.bss`) is
- the entry point had to be the first byte of the blob
- nothing in the file said where it wanted to be loaded
- the kernel couldn't tell a program from random bytes

An ELF file answers all of that in its first few dozen bytes.

## The layout of the file

```
+---------------------+  offset 0
| ELF header          |  52 bytes: magic number, CPU type, entry point, where the next table is
+---------------------+
| Program headers     |  32 bytes each: "put these file bytes at this address"
+---------------------+
| ... padding ...     |
+---------------------+
| code and data       |  the bytes the program headers point at
+---------------------+
| (section headers)   |  for tools like readelf and debuggers; the loader ignores them
+---------------------+
```

### The ELF header

The fields our loader uses (`struct elf32_header` in `elf.h`):

| Field | Must be | Meaning |
|-------|---------|---------|
| `ident[0..3]` | `7F 45 4C 46` | the magic number: `0x7F` and the letters `ELF` |
| `ident[4]` | 1 | 32-bit |
| `ident[5]` | 1 | little endian, like x86 |
| `type` | 2 | an executable (not an object file or library) |
| `machine` | 3 | Intel 386 |
| `entry` | an address inside a loaded segment | where the CPU should start running |
| `phoff`, `phnum`, `phentsize` | | where the program header table is, and how many entries |

### Program headers

The program header table tells the loader what to do. Each entry (`struct elf32_phdr`) describes one **segment**. The kind that matters is `PT_LOAD`: "load this".

| Field | Meaning |
|-------|---------|
| `offset` | where the bytes start in the file |
| `vaddr` | where they go in the program's memory |
| `filesz` | how many bytes to copy from the file |
| `memsz` | how big the segment is in memory |

When `memsz` is bigger than `filesz`, the extra memory is filled with zeros. That is how the `.bss` (global variables that start at zero) takes no space in the file, but exists at run time. Try the `hello` program: it has a 1 KiB zeroed array and checks that it really is zero.

Other segment types (like `PT_GNU_STACK`) are ignored.

## What the loader does

`elf_load` in `src/elf.c`, step by step:

1. **Check the file** (`elf_check`). Nothing is allocated if this fails
2. For each `PT_LOAD` segment:
   1. for every page it covers, make sure a zeroed frame exists and is mapped into the process's address space with the user flag. If two segments share a page, they share the frame
   2. copy `filesz` bytes from the file into those frames. The rest of the segment stays zero
3. Report the `entry` address

Then `user_run` adds a stack and starts a task that jumps to ring 3 at `entry`.

Compare with before: the entry point comes from the file, and the sizes come from the file, so the kernel code no longer has to know anything about how a particular program was built.

## The kernel must not trust the file

Today the ELF files are embedded in the kernel, so we trust them. But the loader is written as if they came from a stranger, because once SlateOS has a filesystem they will. `elf_check` verifies every number before it is used:

- the magic number, the 32-bit and little-endian markers, the type and the CPU
- the program header table is inside the file (and `phnum * phentsize` doesn't overflow)
- for each segment: `filesz <= memsz`, the file bytes are inside the file, and the memory range is inside the part of user memory meant for programs (above `USER_BASE`, below `USER_IMAGE_LIMIT`)
- the entry point is inside a loaded segment

The last-but-one rule is the important one. Without it, a file could say "load me at `0x00100000`" and the kernel would happily copy attacker-chosen bytes over its own code. The checks are written so that the arithmetic can't wrap around: for example `memsz > LIMIT - vaddr` instead of `vaddr + memsz > LIMIT`.

The boot self-test tries a good file and four broken ones (wrong magic, cut-off file, wrong CPU, a segment aimed at kernel memory) and requires the first to pass and the rest to fail.

## How the programs are built now

The Makefile turns `user/hello.c` into `build/hello.elf`:

1. `gcc` compiles and links it with `user/user.ld`
2. `strip` removes the symbols (the loader doesn't need them)
3. `src/userprog.s` embeds the whole ELF file into the kernel with `.incbin`

The linker script now declares one loadable segment (`PHDRS`) that starts at `0x40000000` and contains `.text`, `.rodata`, `.data` and `.bss`. Because the script marks it readable, writable and executable (flags 7), `readelf` shows `RWE`. Splitting it into separate read-only and executable segments needs per-page permissions, which is a later improvement.

## Look at a real ELF file

In the shell:

```
slate> elfinfo hello
hello: 5000 bytes, 32-bit ELF executable for i386
  entry point 0x40000000, 1 program headers
  header 0: LOAD, address 0x40000000, 676 bytes in file, 1700 bytes in memory
```

(The exact numbers will differ.) Notice that the file part is smaller than the memory part: that difference is the `.bss`.

On your computer or in a Codespace, after `make`:

```sh
readelf -h build/hello.elf     # the ELF header
readelf -l build/hello.elf     # the program headers
hexdump -C build/hello.elf | head    # the first bytes: 7f 45 4c 46 ...
```

CI prints the same information in its log.

## Limitations

- Only static executables: no shared libraries or dynamic linking
- Every page is readable, writable and executable. Real systems separate code from data
- The files are still embedded in the kernel. Loading them from a filesystem comes in phase 3
- No command line arguments or environment yet

## Exercises

1. Run `elfinfo evil` and `elfinfo counter`. Which has the biggest gap between the file size and the memory size?
2. Add a bigger zeroed array to `hello` (say 100 KiB). How does the file size change? And the memory size?
3. In `elf_selftest`, add a test where `memsz` is smaller than `filesz`. Does `elf_check` reject it?
4. Make `elf_check` also reject a file with more than one `PT_LOAD` that overlaps another. (Why might that be dangerous?)
5. Harder: split the linker script into two segments: one read-only and one writable. What would the loader need so that the code pages can't be written?
6. Harder: print the program headers of a real Linux binary on your computer with `readelf -l /bin/ls` and compare. What is different?

## What comes next

A small **C library** so programs can use `printf` and `malloc` instead of raw system calls, and a **filesystem** so programs can be loaded from files instead of from inside the kernel.
