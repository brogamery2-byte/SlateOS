.RECIPEPREFIX = >

CC      := gcc
LD      := ld
CFLAGS  := -m32 -std=gnu11 -O2 -Wall -Wextra -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns
LDFLAGS := -m elf_i386 -T linker.ld -nostdlib

# User programs are compiled like the kernel but linked at the user base address.
USER_CFLAGS := $(CFLAGS) -Isrc -Iuser
USER_PROGS  := hello evil counter

BUILD  := build
OBJS   := $(BUILD)/boot.o $(BUILD)/interrupt.o $(BUILD)/switch.o $(BUILD)/gdt.o $(BUILD)/mem.o $(BUILD)/task.o $(BUILD)/user.o $(BUILD)/userprog.o $(BUILD)/kernel.o
USER_BINS := $(foreach p,$(USER_PROGS),$(BUILD)/$(p).bin)
KERNEL := $(BUILD)/slateos.bin
ISO    := $(BUILD)/slateos.iso

.PHONY: all iso run run-headless run-iso clean

all: $(KERNEL)

$(BUILD):
> mkdir -p $(BUILD)

# user programs: compile and link at 0x40000000, then strip down to the raw bytes
$(BUILD)/%.elf: user/%.c user/usys.h user/user.ld src/syscall.h | $(BUILD)
> $(CC) $(USER_CFLAGS) -nostdlib -static -T user/user.ld -o $@ $<

$(BUILD)/%.bin: $(BUILD)/%.elf
> objcopy -O binary $< $@

# the raw user programs get embedded into the kernel
$(BUILD)/userprog.o: src/userprog.s $(USER_BINS) | $(BUILD)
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
