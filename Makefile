.RECIPEPREFIX = >

CC      := gcc
LD      := ld
CFLAGS  := -m32 -std=gnu11 -O2 -Wall -Wextra -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns
LDFLAGS := -m elf_i386 -T linker.ld -nostdlib

# User programs are compiled like the kernel, with the C library's headers.
USER_CFLAGS := $(CFLAGS) -Isrc -Iuser -Iuser/libc/include
USER_PROGS  := hello evil counter libctest echo calc

BUILD  := build
OBJS   := $(BUILD)/boot.o $(BUILD)/interrupt.o $(BUILD)/switch.o $(BUILD)/gdt.o $(BUILD)/mem.o $(BUILD)/task.o $(BUILD)/elf.o $(BUILD)/user.o $(BUILD)/userprog.o $(BUILD)/kernel.o
USER_ELFS := $(foreach p,$(USER_PROGS),$(BUILD)/$(p).elf)
LIBC_OBJS := $(BUILD)/libc/string.o $(BUILD)/libc/stdio.o $(BUILD)/libc/stdlib.o $(BUILD)/libc/syscalls.o
LIBC_HEADERS := $(wildcard user/libc/include/*.h)
KERNEL := $(BUILD)/slateos.bin
ISO    := $(BUILD)/slateos.iso

.PHONY: all iso run run-headless run-iso clean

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

# the ELF files get embedded into the kernel
$(BUILD)/userprog.o: src/userprog.s $(USER_ELFS) | $(BUILD)
> $(CC) -m32 -c $< -o $@

$(BUILD)/%.o: src/%.s | $(BUILD)
> $(CC) -m32 -c $< -o $@

$(BUILD)/%.o: src/%.c | $(BUILD)
> $(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(KERNEL): $(OBJS) linker.ld
> $(LD) $(LDFLAGS) -o $@ $(OBJS)

iso: $(ISO)

$(ISO): $(KERNEL) iso/boot/grub/grub.cfg
> rm -rf $(BUILD)/isodir
> mkdir -p $(BUILD)/isodir/boot/grub
> cp $(KERNEL) $(BUILD)/isodir/boot/slateos.bin
> cp iso/boot/grub/grub.cfg $(BUILD)/isodir/boot/grub/grub.cfg
> grub-mkrescue -o $@ $(BUILD)/isodir

run: $(KERNEL)
> qemu-system-i386 -m 128M -kernel $(KERNEL) -serial stdio

run-headless: $(KERNEL)
> qemu-system-i386 -m 128M -kernel $(KERNEL) -nographic

run-iso: $(ISO)
> qemu-system-i386 -m 128M -cdrom $(ISO) -serial stdio

clean:
> rm -rf $(BUILD)

-include $(OBJS:.o=.d)
