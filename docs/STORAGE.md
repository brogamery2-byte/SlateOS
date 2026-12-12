# How storage works: disks, sectors and partitions (phase 3, part 2)

This page explains how SlateOS talks to a disk. The code is in `src/ata.c` (the driver), `src/blk.c` and `src/blk.h` (the layer above it). Read [FILESYSTEM.md](FILESYSTEM.md) first.

So far every file lived in RAM or inside the kernel, and was lost at power off. A disk keeps its data. This step adds the lowest layers of that: the driver that reads and writes the disk, and the code that finds partitions on it. The file system that puts files on the disk (FAT32) comes next.

## The layers

```
  (next)           a disk file system, mounted next to /tmp
     |
  block layer      "disks" and "partitions": read and write sectors     src/blk.c
     |
  ATA driver       talks to the IDE controller with port I/O           src/ata.c
     |
  hardware         a real disk, or a virtual one in QEMU / UTM
```

The block layer is what lets the file system ignore what kind of disk it is on. Later a SATA or NVMe driver can plug in below it, and nothing above changes.

## Disk basics

A disk is a long row of **sectors** of 512 bytes. You can only read or write whole sectors, and you say which one by its number, counting from 0. That number is the **LBA** (logical block address). A 16 MiB disk has 32768 sectors, numbered 0 to 32767.

## The ATA (IDE) interface

The PC has two IDE **channels**, and each can have two drives (master and slave). That gives four possible disks, named like on Linux:

| Name | Channel | Position |
|------|---------|----------|
| `hda` | primary | master |
| `hdb` | primary | slave |
| `hdc` | secondary | master |
| `hdd` | secondary | slave |

Each channel is a small block of I/O ports (see [HOWWORK.md](../HOWWORK.md) for ports):

| Port (primary) | Meaning |
|----------------|---------|
| `0x1F0` | data, 16 bits at a time |
| `0x1F2` | how many sectors |
| `0x1F3`, `0x1F4`, `0x1F5` | sector number, bits 0-7, 8-15 and 16-23 |
| `0x1F6` | which drive, and sector number bits 24-27 |
| `0x1F7` | status (read), command (write) |
| `0x3F6` | control |

The secondary channel is the same at `0x170` and `0x376`.

### Reading a sector

`transfer_sector` in `ata.c` does this:

1. wait until the drive is not busy (the `BSY` bit in the status)
2. select the drive and write the sector number to the four ports (that is **LBA28**: a 28-bit number, which reaches the first 128 GiB)
3. write the command `0x20` (READ SECTORS) to the command port
4. wait about 400 ns, then poll the status until the drive says `DRQ` ("I have data for you")
5. read 256 words from the data port. The `rep insw` instruction does exactly that in one go

Writing is the same with command `0x30`, and `rep outsw` to send the data. Afterwards the driver sends `FLUSH CACHE` (`0xE7`), because drives hold writes in a cache and the data is only safe once the cache is written out.

This is **PIO** (programmed I/O): the CPU moves every word itself. Real systems use **DMA** (the controller moves the data) and interrupts, which is faster but much more complicated. PIO works on every PC and every emulator, and is simple enough to understand completely. The driver also **polls** the status instead of waiting for interrupts, and turns the drive's interrupts off (a bit in the control port).

The driver turns interrupts off for the time one sector takes to move (`irq_save`), so two tasks can never talk to the drive at the same time.

### Finding the drives

At boot, `ata_init` asks each of the four positions "who are you?" with the `IDENTIFY` command (`0xEC`). A drive that is there answers with 256 words describing itself: its size in sectors, its model name and its features. The code reads:

- **words 60-61**: the number of sectors
- **words 27-46**: the model name, two characters per word, the first one in the high byte
- **word 49, bit 9**: whether the drive supports LBA

When nothing is there, the status port reads 0 or 0xFF (a floating bus). CD-ROM drives are also on the IDE bus; they answer IDENTIFY with a special signature in two ports, and the driver skips them. Each drive found is registered with the block layer.

## The block layer

`blk.c` keeps a list of **block devices**. Each has a name, a size in sectors, and a `read` and a `write` function. The key function is `blk_read`, which first checks that the request is inside the device, and only then calls the driver:

```c
if (lba >= d->sectors || count > d->sectors - lba) return BLK_ERANGE;
```

It is written as `count > sectors - lba` and not `lba + count > sectors` so that the arithmetic can't wrap around. A bug anywhere above can therefore never write outside its device.

### Partitions

A disk is usually divided into **partitions**, each holding its own file system. The old and simple scheme is the **MBR** (master boot record), in sector 0 of the disk:

```
  bytes 0-445     boot code (unused here)
  bytes 446-509   four partition entries of 16 bytes
  bytes 510-511   0x55 0xAA   the signature

  one entry:  boot flag(1)  start CHS(3)  TYPE(1)  end CHS(3)  FIRST SECTOR(4)  SECTOR COUNT(4)
```

`scan_partitions` reads those 4 entries and registers each valid one as a device (`hda1`, `hda2`...) that is a **window** onto the disk: sector 0 of `hda1` is sector `start` of `hda`. Reading from a partition just adds `start` and asks the disk. The scan skips empty entries and entries that don't fit on the disk. It notes, but doesn't support yet, **extended** partitions and **GPT** (the modern scheme, which an MBR marks with type `0xEE`).

## Trying it

In the shell:

```
slate> disks
  NAME    SIZE          KIND       INFO
  hda     16 MiB        disk       QEMU HARDDISK
  hda1    15 MiB        partition  type 0x83, starts at sector 2048
slate> sector hda 0
```

`sector` prints the first 128 bytes of a sector in hexadecimal. Look at sector 0 of a disk with a partition table and find the `55 aa` at the end (it is at offset 510, so use `sector` and look at the last bytes of a bigger dump, or compare to `sector hda1 0`).

### Making a disk for QEMU

```sh
make disk          # creates disk.img: 16 MiB, one partition
make run-headless  # the run targets attach disk.img automatically
```

By hand, QEMU needs one more option: `-drive file=disk.img,format=raw,if=ide,index=0`. The `if=ide` is important: this driver speaks IDE.

### Adding a disk in UTM

In UTM, open the settings of the virtual machine, add a new **drive** and choose **IDE** as its interface (menu names may differ a little between versions). SlateOS will show it as `hda` (or the next free name) on the next start. The machine type should be a standard PC with IDE (the default "i440FX" kind). Without a disk SlateOS works as before.

## Safe tests: the scratch marker

A driver that writes to disks can destroy data, so the self-test is careful:

- **Reading** is always tested: sector 0 reads, reads past the end are refused, and a partition's sector 0 matches the disk's sector `start`
- **Writing** only happens on a disk whose very last sector begins with `SLATEOS-SCRATCH`. That marker says "the last few sectors of this disk are for tests". `make disk` puts it there. Without it, nothing is ever written. The test then uses the four sectors just before the marker: it saves them, writes a pattern with one 4-sector write, reads it back in one go and then sector by sector, **puts the old contents back** and checks that too

CI goes one step further: it takes a checksum of the whole disk image before the boot and compares it afterwards. If any sector had been left changed, the build would fail.

## Limitations

- Only **IDE/ATA** drives. Virtual machines with SATA (AHCI), NVMe or VirtIO disks need other drivers. Many emulators can show a disk as IDE
- **PIO only**, no DMA, no interrupts. It is slow (about a megabyte per second on real hardware, much faster in an emulator)
- **LBA28**: only the first 128 GiB of a disk
- **MBR** partitions only (no extended partitions, no GPT)
- One sector per command. Real drivers send many sectors in one command
- No hot plug: disks are found once, at boot

## Exercises

1. Run `make disk` and `make run-headless`, then `disks`. Which values do you recognise from the commands in the Makefile?
2. Use `sector hda 0` and `sector hda1 0`. Why do they differ?
3. Change the Makefile so that the disk has two partitions. Does `disks` show both?
4. Add a `disk` size line with GiB for big disks.
5. Make the driver time a read with the timer and print how many milliseconds 1000 sectors take (`sector` loops are a start).
6. Harder: add LBA48 so that disks over 128 GiB work. IDENTIFY tells you in words 100-103 if the drive supports it, and the command is `0x24` with a 48-bit number written in two steps.
7. Harder: speed up reads by sending `READ SECTORS` for several sectors in one command and reading them in a loop.

## What comes next

A **file system on the disk**: FAT32 is the plan, because every operating system can read it, so you can put files onto the disk image from your computer, and read the files SlateOS writes. It will be mounted in the virtual file system (for example at `/disk`), next to the initrd and the RAM disk. After that, `fork`, `exec` and `wait`.
