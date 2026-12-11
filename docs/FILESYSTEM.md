# How the file system works (phase 3, part 1)

This page explains how SlateOS stores and finds files. The code is in `src/vfs.c`, `src/fs_tar.c`, `src/fs_ram.c` and `src/fsys.c`, and the file part of the C library is in `user/libc/file.c`. Read [USERMODE.md](USERMODE.md) and [LIBC.md](LIBC.md) first.

## The big picture

A program wants to say "give me the file `/etc/motd`" and not care where the bytes live. In SlateOS they can live in two very different places, and the program can't tell the difference:

```
  program          fopen("/etc/motd")  /  fopen("/tmp/note.txt")
     |
  C library        fopen, fgets, fprintf ...           user/libc/file.c
     |
  system calls     open, read, write, close, ...       int $0x80
     |
  fsys.c           file descriptors, safe pointers
     |
  VFS              paths, mount points, open files     src/vfs.c
     |
  +--------------+--------------+
  |  tarfs       |  ramfs       |                      src/fs_tar.c, src/fs_ram.c
  |  mounted at /|  mounted at  |
  |  read-only   |  /tmp        |
  |              |  read-write  |
  +--------------+--------------+
```

The middle layer is the **virtual file system (VFS)**. Each real file system only has to answer a handful of questions ("how big is this file?", "give me the bytes from here", "list this directory"), and the VFS glues several of them into one tree.

## The initial ramdisk (initrd)

A computer that has just started has no disk driver yet, but the kernel needs files: programs to run, for a start. The classic answer is an **initial ramdisk**: an archive that the bootloader loads into memory together with the kernel. SlateOS goes one step simpler: the archive is part of the kernel file itself.

The Makefile builds it:

1. gather the `initrd/` folder of the source code (text files such as `/etc/motd`)
2. copy every user program (`build/ls.elf` and so on) into `bin/`, without the `.elf`
3. pack the whole tree into `build/initrd.tar` with `tar`
4. `src/initrd.s` embeds that archive in the kernel with `.incbin`

So `/bin/ls` is a real file now, and the programs no longer sit inside the kernel as separate blobs. Adding a program means adding a name to `USER_PROGS` in the Makefile. CI prints the list of files in the archive.

### The tar format

tar ("tape archive") is one of the simplest file formats there is. The archive is a series of entries, each made of:

- a **512-byte header**: the file name (up to 100 characters), its type (a plain file or a directory), its size **written as text in octal**, and the string `ustar` as a magic number
- the file's bytes, padded with zeros up to a multiple of 512

Two empty blocks mark the end. There is no table of contents, so at startup `tarfs_init` walks through the archive once and remembers where each entry is (name, size, and a pointer to its bytes inside the kernel image). Reading a file later is just copying from that pointer. That is all `fs_tar.c` does.

Directories: tar may or may not have a record for each directory. The code copes with both: a directory exists if it has a record or if some file's path starts with it. Listing a directory means looking at every path for the ones that start with the directory name and collecting each different next name once.

## The VFS

Three jobs, in `src/vfs.c`.

### 1. Cleaning up paths

`normalize` turns any path into a clean absolute one. Repeated slashes are collapsed, `.` is dropped and `..` removes the previous name (and does nothing at the top):

```
/etc/../etc//./motd   ->   /etc/motd
```

There is no "current directory" yet, so a relative path such as `etc/motd` is read from `/`.

### 2. Finding the right file system

The mounts are a short table: `/` is the initrd and `/tmp` is the ramdisk. For a path, the VFS picks the mount whose name is the longest match, and gives that file system the rest of the path:

```
/etc/motd       -> tarfs, "/etc/motd"
/tmp/a.txt      -> ramfs, "/a.txt"
/tmp            -> ramfs, "/"        (the root of the RAM disk)
```

This is why `ls /` shows a `tmp` folder (the archive has one) but `ls /tmp` shows something completely different (the contents of the RAM disk).

### 3. Open files

`vfs_open` checks that the file exists (or creates it with `O_CREAT`), refuses writing to a directory or to a read-only file system, empties it for `O_TRUNC`, and finds a free slot in a table of 64 open files. A slot remembers the file system, the path, the flags and the **current position**. `read` and `write` start at that position and move it forward. `lseek` changes it.

Every file system implements the same set of functions (`struct fs_ops` in `vfs.h`). A read-only one simply leaves the writing functions empty, and the VFS answers `EROFS` for them. Errors are negative numbers (`VFS_ENOENT` and friends), so they can't be mistaken for sizes.

## The RAM disk

`fs_ram.c` is a small but complete writable file system. All files and directories are **nodes** in a fixed table of 128. A node has a name, its parent directory and (for files) a block of memory. Finding `/a/b/c` means starting at node 0 and, for each name, looking for a node with that name whose parent is the current one.

Writing is the interesting part. A file's block grows when needed: allocate a bigger one with `kmalloc`, copy, free the old one. The size at least doubles each time, so growing a file by small pieces stays cheap. Writing past the end leaves a gap that reads back as zeros. A file can grow to 256 KiB. Deleting a file frees its memory, and the boot self-test checks that no memory is left over.

The heap is not safe against task switches (see PROCESSES.md), so the writing functions turn interrupts off for the short time they use it.

## File descriptors

A program doesn't use VFS handles directly. It gets a small number, a **file descriptor**, which is its own. Every process has a table of 16 (`task->fds`):

| Descriptor | Meaning |
|-----------|---------|
| 0 | the keyboard (stdin) |
| 1 | the console (stdout) |
| 2 | the console (stderr) |
| 3 to 15 | files the program has opened |

Two processes can both have descriptor 3, and mean different files. When a process ends, the kernel closes all its files, even if the program forgot to.

### The new system calls

| Number | Call | Does |
|--------|------|------|
| 1 | `write(fd, buf, len)` | now takes a descriptor. 1 and 2 are the console |
| 8 | `open(path, flags)` | returns a descriptor |
| 9 | `read(fd, buf, len)` | returns the bytes read, 0 at the end |
| 10 | `close(fd)` | |
| 11 | `lseek(fd, offset, whence)` | moves the position |
| 12 | `stat(path, &st)` | size, and file or directory |
| 13 | `readdir(fd, index, &entry)` | the n-th entry of an open directory |
| 14 | `mkdir(path)` | |
| 15 | `unlink(path)` | deletes a file or an empty directory |

As always, the kernel trusts nothing from the program: paths are copied out of user memory one page at a time (`user_copy_string`), and every buffer is checked before the kernel reads or writes it.

## Programs are files now

Until now the programs were embedded in the kernel one by one. Now `user_run` reads `/bin/NAME` through the VFS, checks it with the ELF loader and starts it. A path starting with `/` runs that file directly.

The shell uses this too: any word that is not a built-in command is the name of a program in `/bin`. Typing `ls /bin` runs `/bin/ls`. A trailing `&` starts the program in the background.

## The C library side

`fopen`, `fgets`, `fprintf`, `fread`, `fwrite`, `fclose`, `opendir`, `readdir`, `stat`, `mkdir` and `remove` are all small functions on top of those system calls. `FILE` is just a descriptor plus a 512-byte read buffer, so that `fgets` does not need a system call for every character.

## The first tools

These little programs are the beginning of the Slate Toolbox. They are in `user/`:

| Program | Does |
|---------|------|
| `ls [path]` | lists a directory |
| `cat FILE...` | prints files |
| `wc FILE...` | counts lines, words and bytes |
| `cp SRC DST` | copies a file |
| `write FILE words...` | writes the words into a file |
| `mkdir DIR...` | makes directories |
| `rm FILE...` | deletes files and empty directories |

## Try it

```
slate> ls /
slate> ls /bin
slate> cat /etc/motd
slate> wc /home/welcome.txt
slate> write /tmp/note.txt hello from SlateOS
slate> cat /tmp/note.txt
slate> cp /etc/motd /tmp/motd
slate> ls /tmp
slate> rm /tmp/note.txt
slate> write /etc/x oops           (fails: the ramdisk is read-only)
slate> calc &                      (a program in the background)
```

## Tests

- `vfs_selftest` runs inside the kernel at boot: path cleanup, reading, listing, read-only checks, creating, writing, appending, truncating and deleting files in `/tmp`, a 100 KB file written in pieces, and finally a check that **no memory leaked**
- `filetest` is a user program that does the same through the system calls and the C library, from the other side

Both must pass, or CI turns red.

## Limitations

- **Nothing is saved.** `/tmp` is in RAM and the initrd is part of the kernel. A real disk comes next
- No current directory, no file permissions or owners (that is what the users phase is for)
- The RAM disk has at most 128 files and directories, and files up to 256 KiB
- Operations look files up by path every time, instead of keeping a pointer to the file. A file that is deleted while it is open then simply fails to read
- `r+` files in the C library should not mix reading and writing, because of the read buffer

## Exercises

1. Run `ls /bin`. Which programs do you recognise? Find the same names in `USER_PROGS` in the Makefile
2. `write /tmp/a one` then `write /tmp/a two` then `cat /tmp/a`. Why does it say two? (Look at what mode `write` opens with)
3. Write `user/head.c`: print the first 5 lines of a file
4. Write `user/grep.c`: print the lines of a file that contain a word. `strstr` helps
5. Add `tree`: list a directory and everything below it
6. Add a new file to `initrd/` and run `make`. Where does it show up?
7. Harder: add a current directory to each process, with a `cd` command and a `chdir` system call. Relative paths then start there
8. Harder: add a third file system mounted at `/dev` with a file `null` that swallows what is written to it, and `zero` that reads as endless zero bytes

## What comes next

Files that **survive a reboot**: a disk driver, and a real disk file system such as FAT32 that the VFS can mount next to the others. After that the shell moves out of the kernel into a program of its own, and the Toolbox grows.
