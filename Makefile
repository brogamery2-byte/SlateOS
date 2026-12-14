.RECIPEPREFIX = >

CC      := gcc
LD      := ld
CFLAGS  := -m32 -std=gnu11 -O2 -Wall -Wextra -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns
LDFLAGS := -m elf_i386 -T linker.ld -nostdlib

# User programs are compiled like the kernel, with the C library's headers.
USER_CFLAGS := $(CFLAGS) -Isrc -Iuser -Iuser/libc/include
USER_PROGS  := hello evil counter libctest echo calc ls cat wc mkdir rm cp write filetest forktest sh

BUILD  := build
OBJS   := $(BUILD)/boot.o $(BUILD)/interrupt.o $(BUILD)/switch.o $(BUILD)/gdt.o $(BUILD)/mem.o $(BUILD)/kstring.o $(BUILD)/vfs.o $(BUILD)/fs_tar.o $(BUILD)/fs_ram.o $(BUILD)/fsys.o $(BUILD)/blk.o $(BUILD)/ata.o $(BUILD)/task.o $(BUILD)/process.o $(BUILD)/elf.o $(BUILD)/user.o $(BUILD)/initrd.o $(BUILD)/kernel.o
USER_ELFS := $(foreach p,$(USER_PROGS),$(BUILD)/$(p).elf)
LIBC_OBJS := $(BUILD)/libc/string.o $(BUILD)/libc/stdio.o $(BUILD)/libc/stdlib.o $(BUILD)/libc/syscalls.o $(BUILD)/libc/file.o $(BUILD)/libc/process.o
LIBC_HEADERS := $(wildcard user/libc/include/*.h) $(wildcard user/libc/include/sys/*.h)
INITRD_FILES := $(shell find initrd -type f)
KERNEL := $(BUILD)/slateos.bin
ISO    := $(BUILD)/slateos.iso

# A disk for the virtual machine. 'make disk' creates one, and then the run targets attach it.
DISK      := disk.img
DISK_ARGS = -drive file=$(DISK),format=raw,if=ide,index=0
QEMU_DISK = $(if $(wildcard $(DISK)),$(DISK_ARGS))

.PHONY: all iso run run-headless run-iso clean disk

all: $(KERNEL)

$(BUILD):
> mkdir -p $(BUILD)

$(BUILD)/libc:
> mkdir -p $(BUILD)/libc

# the C library for user programs
$(BUILD)/libc/crt0.o: user/libc/crt0.s | $(BUILD)/libc
> $(CC) -m32 -c $< -o $@

$(BUILD)/libc/%.o: user/libc/%.c user/usys.h src/syscall.h $(LIBC_HEADERS) | $(BUILD)/libc
> $(CC) $(USER_CFLAGS) -c $< -o $@

# user programs: compile and link with the C library into an ELF executable at 0x40000000, then strip the symbols
$(BUILD)/%.elf: user/%.c user/user.ld $(BUILD)/libc/crt0.o $(LIBC_OBJS) $(LIBC_HEADERS) | $(BUILD)
> $(CC) $(USER_CFLAGS) -nostdlib -static -T user/user.ld -o $@ $(BUILD)/libc/crt0.o $< $(LIBC_OBJS)
> strip --strip-all $@

# the initial ramdisk: a tar archive of the initrd/ folder plus all the programs in /bin
$(BUILD)/initrd.tar: $(USER_ELFS) $(INITRD_FILES) | $(BUILD)
> rm -rf $(BUILD)/initrd_root
> mkdir -p $(BUILD)/initrd_root/bin
> cp -r initrd/. $(BUILD)/initrd_root/
> for p in $(USER_PROGS); do cp $(BUILD)/$$p.elf $(BUILD)/initrd_root/bin/$$p; done
> tar --format=ustar --owner=0 --group=0 --numeric-owner --mtime=@0 --sort=name -cf $@ -C $(BUILD)/initrd_root .

# the archive gets embedded into the kernel
$(BUILD)/initrd.o: src/initrd.s $(BUILD)/initrd.tar | $(BUILD)
> $(CC) -m32 -c $< -o $@

$(BUILD)/%.o: src/%.s | $(BUILD)
> $(CC) -m32 -c $< -o $@

$(BUILD)/%.o: src/%.c | $(BUILD)
> $(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(KERNEL): $(OBJS) linker.ld
> $(LD) $(LDFLAGS) -o $@ $(OBJS)

# A 16 MiB test disk with one partition. The last sector carries the scratch marker,
# which tells the kernel's self-test that the last few sectors may be overwritten.
disk:
> dd if=/dev/zero of=$(DISK) bs=1M count=16 2>/dev/null
> printf 'label: dos\nstart=2048, size=30720, type=83\n' | sfdisk $(DISK) >/dev/null
> printf 'SLATEOS-SCRATCH' | dd of=$(DISK) bs=512 seek=32767 conv=notrunc 2>/dev/null
> @echo "Created $(DISK). The run targets attach it automatically."

iso: $(ISO)

$(ISO): $(KERNEL) iso/boot/grub/grub.cfg
> rm -rf $(BUILD)/isodir
> mkdir -p $(BUILD)/isodir/boot/grub
> cp $(KERNEL) $(BUILD)/isodir/boot/slateos.bin
> cp iso/boot/grub/grub.cfg $(BUILD)/isodir/boot/grub/grub.cfg
> grub-mkrescue -o $@ $(BUILD)/isodir

run: $(KERNEL)
> qemu-system-i386 -m 128M -kernel $(KERNEL) -serial stdio $(QEMU_DISK)

run-headless: $(KERNEL)
> qemu-system-i386 -m 128M -kernel $(KERNEL) -nographic $(QEMU_DISK)

run-iso: $(ISO)
> qemu-system-i386 -m 128M -cdrom $(ISO) -serial stdio $(QEMU_DISK)

clean:
> rm -rf $(BUILD)

-include $(OBJS:.o=.d)
