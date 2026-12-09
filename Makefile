.RECIPEPREFIX = >

CC      := gcc
LD      := ld
CFLAGS  := -m32 -std=gnu11 -O2 -Wall -Wextra -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns
LDFLAGS := -m elf_i386 -T linker.ld -nostdlib

BUILD  := build
OBJS   := $(BUILD)/boot.o $(BUILD)/interrupt.o $(BUILD)/kernel.o
KERNEL := $(BUILD)/slateos.bin
ISO    := $(BUILD)/slateos.iso

.PHONY: all iso run run-headless run-iso clean

all: $(KERNEL)

$(BUILD):
> mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.s | $(BUILD)
> $(CC) -m32 -c $< -o $@

$(BUILD)/%.o: src/%.c | $(BUILD)
> $(CC) $(CFLAGS) -c $< -o $@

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
> qemu-system-i386 -kernel $(KERNEL) -serial stdio

run-headless: $(KERNEL)
> qemu-system-i386 -kernel $(KERNEL) -nographic

run-iso: $(ISO)
> qemu-system-i386 -cdrom $(ISO) -serial stdio

clean:
> rm -rf $(BUILD)
