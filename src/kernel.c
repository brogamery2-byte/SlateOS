/*
 * SlateOS kernel - phase 3
 *
 * Boots through Multiboot (GRUB, or QEMU -kernel), sets up its own GDT and
 * IDT, handles CPU exceptions, hardware interrupts and system calls, manages
 * memory (frames, paging, heap, see mem.c), runs several tasks at once with a
 * preemptive scheduler (see task.c), mounts a virtual file system (see vfs.c),
 * finds disks (see blk.c and ata.c), runs user programs from files in ring 3,
 * each in an address space of its own (see user.c and elf.c), lets programs
 * start programs (fork, exec and wait, see process.c), and hosts a tiny
 * built-in shell on a VGA text console plus a serial console.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>
#include "mem.h"
#include "cpu.h"
#include "gdt.h"
#include "regs.h"
#include "task.h"
#include "user.h"
#include "process.h"
#include "elf.h"
#include "vfs.h"
#include "fsys.h"
#include "blk.h"
#include "syscall.h"

#define SLATEOS_VERSION "0.0.11"
#define MULTIBOOT_MAGIC 0x2BADB002u
#define TIMER_HZ 100

/* the initial ramdisk, from initrd.s */
extern const uint8_t initrd_start[];
extern const uint8_t initrd_end[];

/* ---------- port I/O ---------- */

static inline void outb(uint16_t port, uint8_t val) {
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t ret;
    __asm__ volatile("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static void io_wait(void) {
    outb(0x80, 0);   /* writing to an unused port takes a moment */
}

/* ---------- serial (COM1) ---------- */

#define COM1 0x3F8
static bool serial_ok = false;

static void serial_init(void) {
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1 + 0, 0x03);
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);
    outb(COM1 + 2, 0xC7);
    outb(COM1 + 4, 0x1E);   /* loopback self-test */
    outb(COM1 + 0, 0xAE);
    if (inb(COM1 + 0) != 0xAE) return;   /* no serial port present */
    outb(COM1 + 4, 0x0F);
    serial_ok = true;
}

static void serial_putc(char c) {
    if (!serial_ok) return;
    for (uint32_t i = 0; i < 100000 && !(inb(COM1 + 5) & 0x20); i++) {}
    outb(COM1, (uint8_t)c);
}

static void serial_write(const char *s) {
    while (*s) serial_putc(*s++);
}

static int serial_getc_nb(void) {
    if (!serial_ok || !(inb(COM1 + 5) & 0x01)) return -1;
    return inb(COM1);
}

/* ---------- VGA text console ---------- */

#define VGA_W 80
#define VGA_H 25

enum { C_GREY = 0x07, C_CYAN = 0x0B, C_GREEN = 0x0A, C_RED = 0x0C, C_WHITE = 0x0F };

static volatile uint16_t *const vga = (volatile uint16_t *)0xB8000;
static size_t row = 0, col = 0;
static uint8_t color = C_GREY;

static uint16_t vga_entry(char c, uint8_t attr) {
    return (uint16_t)(uint8_t)c | ((uint16_t)attr << 8);
}

static void cursor_update(void) {
    uint16_t pos = (uint16_t)(row * VGA_W + col);
    outb(0x3D4, 0x0F);
    outb(0x3D5, (uint8_t)(pos & 0xFF));
    outb(0x3D4, 0x0E);
    outb(0x3D5, (uint8_t)((pos >> 8) & 0xFF));
}

static void scroll(void) {
    for (size_t y = 1; y < VGA_H; y++)
        for (size_t x = 0; x < VGA_W; x++)
            vga[(y - 1) * VGA_W + x] = vga[y * VGA_W + x];
    for (size_t x = 0; x < VGA_W; x++)
        vga[(VGA_H - 1) * VGA_W + x] = vga_entry(' ', color);
    row = VGA_H - 1;
}

static void term_clear(void) {
    for (size_t i = 0; i < VGA_W * VGA_H; i++) vga[i] = vga_entry(' ', color);
    row = col = 0;
    cursor_update();
    serial_write("\x1b[2J\x1b[H");
}

static void term_putc(char c) {
    if (c == '\n') serial_putc('\r');
    if (c == '\b') serial_write("\b \b");
    else serial_putc(c);

    switch (c) {
    case '\n':
        col = 0;
        row++;
        break;
    case '\r':
        col = 0;
        break;
    case '\b':
        if (col > 0) {
            col--;
            vga[row * VGA_W + col] = vga_entry(' ', color);
        }
        break;
    default:
        vga[row * VGA_W + col] = vga_entry(c, color);
        if (++col == VGA_W) {
            col = 0;
            row++;
        }
        break;
    }
    if (row >= VGA_H) scroll();
    cursor_update();
}

static void term_write(const char *s) {
    while (*s) term_putc(*s++);
}

static void println(const char *s) {
    term_write(s);
    term_putc('\n');
}

static void term_dec(uint32_t v) {
    char buf[11];
    int i = 0;
    if (v == 0) {
        term_putc('0');
        return;
    }
    while (v) {
        buf[i++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (i--) term_putc(buf[i]);
}

/* ---------- kprintf ---------- */

static void kprint_uint(uint32_t v, uint32_t base) {
    char buf[32];
    int i = 0;
    if (v == 0) {
        term_putc('0');
        return;
    }
    while (v) {
        uint32_t d = v % base;
        buf[i++] = (char)(d < 10 ? '0' + d : 'a' + (d - 10));
        v /= base;
    }
    while (i--) term_putc(buf[i]);
}

/* Supports %s %c %d %u %x %p and %%. */
static void kprintf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            term_putc(*fmt);
            continue;
        }
        fmt++;
        switch (*fmt) {
        case 's': {
            const char *s = va_arg(ap, const char *);
            term_write(s ? s : "(null)");
            break;
        }
        case 'c':
            term_putc((char)va_arg(ap, int));
            break;
        case 'd': {
            int v = va_arg(ap, int);
            if (v < 0) {
                term_putc('-');
                kprint_uint((uint32_t)0 - (uint32_t)v, 10);
            } else {
                kprint_uint((uint32_t)v, 10);
            }
            break;
        }
        case 'u':
            kprint_uint(va_arg(ap, uint32_t), 10);
            break;
        case 'x':
            kprint_uint(va_arg(ap, uint32_t), 16);
            break;
        case 'p':
            term_write("0x");
            kprint_uint(va_arg(ap, uint32_t), 16);
            break;
        case '%':
            term_putc('%');
            break;
        case 0:
            va_end(ap);
            return;
        default:
            term_putc('%');
            term_putc(*fmt);
            break;
        }
    }
    va_end(ap);
}

/* ---------- IDT (interrupts) ---------- */

struct dt_ptr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

struct idt_entry {
    uint16_t base_low;
    uint16_t sel;
    uint8_t  zero;
    uint8_t  flags;
    uint16_t base_high;
} __attribute__((packed));

static struct idt_entry idt[256];
static struct dt_ptr idt_ptr;

extern void idt_flush(uint32_t ptr);
extern uint32_t isr_stub_table[48];   /* from interrupt.s */
extern void isr_syscall(void);        /* from interrupt.s */

static void idt_set(int n, uint32_t handler, uint8_t flags) {
    idt[n].base_low  = handler & 0xFFFF;
    idt[n].base_high = (handler >> 16) & 0xFFFF;
    idt[n].sel       = 0x08;   /* kernel code segment */
    idt[n].zero      = 0;
    idt[n].flags     = flags;
}

static void idt_init(void) {
    idt_ptr.limit = sizeof(idt) - 1;
    idt_ptr.base  = (uint32_t)&idt;

    /* 0x8E = present, ring 0 only, 32-bit interrupt gate */
    for (int i = 0; i < 48; i++) idt_set(i, isr_stub_table[i], 0x8E);

    /* 0xEE = the same, but ring 3 may use it with the int instruction.
       This is the door user programs use to call the kernel. */
    idt_set(128, (uint32_t)isr_syscall, 0xEE);

    idt_flush((uint32_t)&idt_ptr);
}

/* ---------- PIC (hardware interrupt controller) ---------- */

static void pic_init(void) {
    outb(0x20, 0x11); io_wait();
    outb(0xA0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait();   /* master PIC: IRQ 0-7  -> vectors 32-39 */
    outb(0xA1, 0x28); io_wait();   /* slave PIC:  IRQ 8-15 -> vectors 40-47 */
    outb(0x21, 0x04); io_wait();
    outb(0xA1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait();
    outb(0xA1, 0x01); io_wait();
    outb(0x21, 0xFC);              /* allow only IRQ0 (timer) and IRQ1 (keyboard) */
    outb(0xA1, 0xFF);
}

static void pic_eoi(uint32_t irq) {
    if (irq >= 8) outb(0xA0, 0x20);
    outb(0x20, 0x20);
}

/* ---------- interrupt handling ---------- */

static const char *const exception_names[32] = {
    "Divide error", "Debug", "Non-maskable interrupt", "Breakpoint",
    "Overflow", "Bound range exceeded", "Invalid opcode", "Device not available",
    "Double fault", "Coprocessor segment overrun", "Invalid TSS", "Segment not present",
    "Stack-segment fault", "General protection fault", "Page fault", "Reserved",
    "x87 floating-point error", "Alignment check", "Machine check", "SIMD floating-point error",
    "Virtualization error", "Control protection error", "Reserved", "Reserved",
    "Reserved", "Reserved", "Reserved", "Reserved",
    "Reserved", "Reserved", "Security exception", "Reserved"
};

static void (*irq_handlers[16])(void);

static volatile uint32_t ticks = 0;

static volatile uint32_t syscall_count = 0;   /* how many system calls were made */
static volatile uint32_t user_crashes = 0;    /* how many user programs the CPU stopped */
static volatile int user_last_exit = -1;      /* exit code of the last user program that exited */

static int console_read_char(void);           /* defined with the keyboard code below */

static void kernel_panic(struct regs *r) {
    color = C_RED;
    println("");
    term_write("KERNEL PANIC: ");
    println(exception_names[r->int_no]);
    kprintf("  vector %u, error code %p\n", r->int_no, r->err_code);
    kprintf("  eip %p, cs %p, eflags %p\n", r->eip, r->cs, r->eflags);
    kprintf("  running task: %s\n", task_current() ? task_current()->name : "(none)");

    if (r->int_no == 14) {
        uint32_t cr2;
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));   /* the address that faulted */
        kprintf("  page fault at address %p: %s on a %s in %s mode\n", cr2,
                (r->err_code & 1) ? "protection violation" : "page not present",
                (r->err_code & 2) ? "write" : "read",
                (r->err_code & 4) ? "user" : "kernel");
    }

    println("System halted.");
    for (;;) __asm__ volatile("cli; hlt");
}

/* A user program caused an exception. That is the program's fault, not the
   kernel's: kill the program and carry on. */
static void user_fault(struct regs *r) {
    color = C_RED;
    kprintf("\n[%s crashed: %s at eip %p", task_current()->name, exception_names[r->int_no], r->eip);
    if (r->int_no == 14) {
        uint32_t cr2;
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
        kprintf(", address %p (%s)", cr2,
                (r->err_code & 1) ? "protection violation" : "page not present");
    }
    println("]");
    println("The CPU stopped it. The kernel is fine and keeps running.");
    color = C_GREY;
    user_crashes++;
    task_current()->exit_code = 139;   /* the usual number for a crash */
    task_exit();
}

/* System calls: eax = number, ebx/ecx/edx = arguments, result in eax. */
static void syscall_handler(struct regs *r) {
    syscall_count++;
    switch (r->eax) {
    case SYS_EXIT:
        user_last_exit = (int)r->ebx;
        task_current()->exit_code = (int)r->ebx;   /* kept for the parent, which may wait for it */
        kprintf("[%s exited with code %d]\n", task_current()->name, (int)r->ebx);
        task_exit();
        break;
    case SYS_WRITE: {
        uint32_t fd = r->ebx;
        uint32_t ptr = r->ecx;
        uint32_t len = r->edx;
        if (fd == 1 || fd == 2) {   /* the console */
            /* never trust a pointer from user mode */
            if (len > 1024 || !user_range_ok(ptr, len)) {
                r->eax = (uint32_t)-1;
                break;
            }
            for (uint32_t i = 0; i < len; i++) term_putc(((const char *)ptr)[i]);
            r->eax = len;
        } else {
            r->eax = (uint32_t)fsys_call(SYS_WRITE, fd, ptr, len);
        }
        break;
    }
    case SYS_READ:
        if (r->ebx == 0) {   /* the keyboard: one character at a time */
            if (r->edx == 0) {
                r->eax = 0;
            } else if (!user_range_ok(r->ecx, 1)) {
                r->eax = (uint32_t)-1;
            } else {
                *(char *)r->ecx = (char)console_read_char();
                r->eax = 1;
            }
        } else {
            r->eax = (uint32_t)fsys_call(SYS_READ, r->ebx, r->ecx, r->edx);
        }
        break;
    case SYS_GETPID:
        r->eax = task_current()->id;
        break;
    case SYS_SLEEP:
        task_sleep(r->ebx);
        r->eax = 0;
        break;
    case SYS_UPTIME:
        r->eax = ticks * (1000 / TIMER_HZ);
        break;
    case SYS_YIELD:
        task_yield();
        r->eax = 0;
        break;
    case SYS_SBRK:
        r->eax = user_sbrk((int32_t)r->ebx);
        break;
    case SYS_GETCHAR:
        r->eax = (uint32_t)console_read_char();
        break;
    case SYS_OPEN:
    case SYS_CLOSE:
    case SYS_LSEEK:
    case SYS_STAT:
    case SYS_READDIR:
    case SYS_MKDIR:
    case SYS_UNLINK:
        r->eax = (uint32_t)fsys_call(r->eax, r->ebx, r->ecx, r->edx);
        break;
    case SYS_FORK:
        r->eax = (uint32_t)process_fork(r);
        break;
    case SYS_EXEC:
        r->eax = (uint32_t)process_exec(r, r->ebx, r->ecx);   /* on success this rewrote r: the program is a new one */
        break;
    case SYS_WAITPID:
        r->eax = (uint32_t)process_wait(r->ebx, r->ecx, r->edx);
        break;
    default:
        r->eax = (uint32_t)-1;   /* unknown system call */
        break;
    }
}

/* Called from isr_common in interrupt.s for every interrupt. */
void isr_handler(struct regs *r) {
    if (r->int_no < 32) {
        if ((r->cs & 3) == 3) user_fault(r);   /* the exception came from user mode */
        else kernel_panic(r);
    } else if (r->int_no < 48) {
        uint32_t irq = r->int_no - 32;
        pic_eoi(irq);   /* acknowledge first: the handler may switch to another task */
        if (irq_handlers[irq]) irq_handlers[irq]();
    } else if (r->int_no == 128) {
        syscall_handler(r);
    }
}

/* ---------- timer (PIT, IRQ0) ---------- */

static void timer_irq(void) {
    ticks++;
    sched_tick(ticks);   /* may switch to another task */
}

static void timer_init(uint32_t hz) {
    uint32_t divisor = 1193182 / hz;   /* the PIT runs at 1.193182 MHz */
    outb(0x43, 0x36);
    outb(0x40, (uint8_t)(divisor & 0xFF));
    outb(0x40, (uint8_t)((divisor >> 8) & 0xFF));
    irq_handlers[0] = timer_irq;
}

/* ---------- keyboard (PS/2, IRQ1) ---------- */

/* Scancode set 1 to ASCII. 8 = backspace, 9 = tab, 10 = enter, 27 = escape,
   34 = double quote, 39 = apostrophe, 92 = backslash. */
static const char keymap[128] = {
    0, 27, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', 8, 9,
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', 10, 0,
    'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', 39, '`', 0, 92,
    'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0, '*', 0, ' '
};

static const char keymap_shift[128] = {
    0, 27, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', 8, 9,
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', 10, 0,
    'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', 34, '~', 0, '|',
    'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0, '*', 0, ' '
};

#define KBD_BUF_SIZE 64
static volatile char kbd_buf[KBD_BUF_SIZE];
static volatile uint32_t kbd_head = 0;   /* written by the interrupt handler */
static volatile uint32_t kbd_tail = 0;   /* read by the shell */

static void keyboard_irq(void) {
    static bool shift = false;
    uint8_t sc = inb(0x60);

    if (sc == 0x2A || sc == 0x36) { shift = true;  return; }
    if (sc == 0xAA || sc == 0xB6) { shift = false; return; }
    if (sc & 0x80) return;   /* key release or extended prefix */

    char c = shift ? keymap_shift[sc] : keymap[sc];
    if (!c) return;

    uint32_t next = (kbd_head + 1) % KBD_BUF_SIZE;
    if (next == kbd_tail) return;   /* buffer full: drop the key */
    kbd_buf[kbd_head] = c;
    kbd_head = next;
}

static void keyboard_init(void) {
    while (inb(0x64) & 1) inb(0x60);   /* drop anything the bootloader left behind */
    irq_handlers[1] = keyboard_irq;
}

/* Wait for a character from the keyboard or the serial port. */
static char getc_blocking(void) {
    for (;;) {
        if (kbd_tail != kbd_head) {
            char c = kbd_buf[kbd_tail];
            kbd_tail = (kbd_tail + 1) % KBD_BUF_SIZE;
            return c;
        }

        int s = serial_getc_nb();
        if (s >= 0) {
            if (s == 13) return 10;
            if (s == 127) return 8;
            return (char)s;
        }

        __asm__ volatile("hlt");   /* sleep until the next interrupt */
    }
}

/*
 * The same for a user program (the getchar system call). It checks 100 times a
 * second and sleeps in between, so every other task keeps running while it waits.
 */
static int console_read_char(void) {
    for (;;) {
        if (kbd_tail != kbd_head) {
            char c = kbd_buf[kbd_tail];
            kbd_tail = (kbd_tail + 1) % KBD_BUF_SIZE;
            return (unsigned char)c;
        }

        int s = serial_getc_nb();
        if (s >= 0) {
            if (s == 13) return 10;
            if (s == 127) return 8;
            return s;
        }

        task_sleep(10);
    }
}

/* ---------- tasks used by the shell and the self-test ---------- */

static bool sched_ok = false;

/* Does nothing but count, as fast as it can. Shows that tasks are preempted. */
static void spin_entry(void *arg) {
    (void)arg;
    for (;;) task_current()->work++;
}

/* Counts about ten times a second and sleeps in between. */
static void worker_entry(void *arg) {
    (void)arg;
    for (;;) {
        task_current()->work++;
        task_sleep(100);
    }
}

/* ---------- tiny shell ---------- */

static uint32_t boot_magic;
static const uint32_t *mbi;
static bool mem_ready = false;
static bool vfs_ready = false;

static bool streq(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static uint32_t slen(const char *s) {
    uint32_t n = 0;
    while (s[n]) n++;
    return n;
}

static bool parse_uint(const char *s, uint32_t *out) {
    if (!*s) return false;
    uint32_t v = 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9') return false;
        v = v * 10 + (uint32_t)(*s - '0');
    }
    *out = v;
    return true;
}

/* Copy the first word of s into word, and return the rest of s with the spaces in front of it skipped. */
static const char *split_word(const char *s, char *word, uint32_t max) {
    uint32_t n = 0;
    while (*s && *s != ' ') {
        if (n + 1 < max) word[n++] = *s;
        s++;
    }
    word[n] = 0;
    while (*s == ' ') s++;
    return s;
}

static uint32_t digits(uint32_t v) {
    uint32_t n = 1;
    while (v >= 10) {
        v /= 10;
        n++;
    }
    return n;
}

/* Print spaces until `used` characters have grown to `width`. */
static void pad_to(uint32_t width, uint32_t used) {
    for (uint32_t i = used; i < width; i++) term_putc(' ');
}

static void print_num_col(uint32_t v, uint32_t width) {
    pad_to(width, digits(v));
    term_dec(v);
}

/* Print the lowest `count` hexadecimal digits of v, with leading zeros. */
static void put_hex_digits(uint32_t v, uint32_t count) {
    for (int i = (int)count - 1; i >= 0; i--) {
        uint32_t d = (v >> (i * 4)) & 0xF;
        term_putc((char)(d < 10 ? '0' + d : 'a' + (d - 10)));
    }
}

static void readline(char *buf, size_t max) {
    size_t n = 0;
    for (;;) {
        char c = getc_blocking();
        if (c == 10) {
            term_putc('\n');
            buf[n] = 0;
            return;
        }
        if (c == 8) {
            if (n > 0) {
                n--;
                term_putc('\b');
            }
            continue;
        }
        if (c >= 32 && c < 127 && n + 1 < max) {
            buf[n++] = c;
            term_putc(c);
        }
    }
}

static void cmd_help(void) {
    println("SlateOS shell - built-in commands:");
    println("  help          show this list");
    println("  version       show the SlateOS version");
    println("  about         what SlateOS is");
    println("  echo ...      print text");
    println("  uptime        time since boot, from the timer");
    println("  mem           memory and heap usage");
    println("  memtest       run the memory self-test again");
    println("  disks         list disks and partitions");
    println("  sector D N    hex dump of sector N of disk or partition D");
    println("  ps            list tasks");
    println("  spawn WHAT    start a kernel task: worker or spin");
    println("  kill ID       stop a task");
    println("  run NAME ...  run a program and wait for it, with arguments");
    println("  start NAME .. start a program in the background (or end a line with &)");
    println("  elfinfo NAME  show the ELF header and segments of a program");
    println("  clear         clear the screen");
    println("  crash         trigger a CPU exception on purpose");
    println("  pagefault     read from address 0 (page fault)");
    println("  reboot        restart the machine");
    println("  halt          stop the CPU");
    println("Any other word runs the program with that name from /bin. Try:");
    println("  ls /     ls /bin     cat /etc/motd     wc /README.txt     calc");
    println("  write /tmp/a.txt hello     cat /tmp/a.txt     cp /etc/motd /tmp/m     rm /tmp/m");
    println("  sh           a shell that is a program (uses fork, exec and wait). Leave it with: exit");
}

static void cmd_uptime(void) {
    kprintf("Uptime: %u s (%u ticks)\n", ticks / TIMER_HZ, ticks);
}

static void cmd_mem(void) {
    if (!mem_ready) {
        println("The memory manager is not available.");
        return;
    }
    uint32_t used, blocks, mapped;
    heap_stats(&used, &blocks, &mapped);
    kprintf("Physical memory: %u KiB free of %u KiB usable\n",
            pmm_free_frames() * 4, pmm_total_frames() * 4);
    kprintf("Kernel heap:     %u bytes in %u blocks in use, %u KiB mapped\n",
            used, blocks, mapped / 1024);
    if (boot_magic == MULTIBOOT_MAGIC && (mbi[0] & 1))
        kprintf("Bootloader says: %u KiB lower, %u KiB upper\n", mbi[1], mbi[2]);
}

static void cmd_memtest(void) {
    if (!mem_ready) {
        println("The memory manager is not available.");
        return;
    }
    /* The heap is not safe against task switches yet, so keep interrupts off. */
    uint32_t f = irq_save();
    bool passed = memory_selftest();
    irq_restore(f);
    println(passed ? "Memory self-test passed." : "Memory self-test FAILED.");
}

static void cmd_disks(void) {
    uint32_t n = blk_count();
    if (n == 0) {
        println("No disks found. See docs/STORAGE.md to attach one to the virtual machine.");
        return;
    }
    println("  NAME    SIZE          KIND       INFO");
    for (uint32_t i = 0; i < n; i++) {
        const struct blkdev *d = blk_get(i);
        uint32_t mib = d->sectors / 2048;
        term_write("  ");
        term_write(d->name);
        pad_to(8, slen(d->name));
        kprintf("%u MiB", mib);
        pad_to(14, digits(mib) + 4);
        if (d->is_partition) {
            term_write("partition  ");
            kprintf("type 0x%x, starts at sector %u\n", (uint32_t)d->part_type, d->start);
        } else {
            term_write("disk       ");
            println(d->model);
            if (d->has_gpt) println("          (GPT partition table: not supported yet)");
            if (d->has_extended) println("          (extended partitions are not supported yet)");
        }
    }
}

/* Show the first 128 bytes of a sector in hexadecimal, and as text. */
static void cmd_sector(const char *args) {
    char name[16];
    const char *rest = split_word(args, name, sizeof name);
    uint32_t lba;
    if (!name[0] || !parse_uint(rest, &lba)) {
        println("Usage: sector DEVICE NUMBER   (for example: sector hda 0)");
        return;
    }
    struct blkdev *d = blk_find(name);
    if (!d) {
        kprintf("No such disk or partition: %s (see 'disks')\n", name);
        return;
    }

    uint8_t buf[BLK_SECTOR_SIZE];
    uint32_t f = irq_save();
    int r = blk_read(d, lba, 1, buf);
    irq_restore(f);
    if (r != BLK_OK) {
        kprintf("Cannot read sector %u of %s (error %d)\n", lba, name, r);
        return;
    }

    kprintf("%s, sector %u (the first 128 of 512 bytes):\n", name, lba);
    for (uint32_t off = 0; off < 128; off += 16) {
        put_hex_digits(off, 4);
        term_write("  ");
        for (uint32_t i = 0; i < 16; i++) {
            put_hex_digits(buf[off + i], 2);
            term_putc(' ');
        }
        term_putc(' ');
        for (uint32_t i = 0; i < 16; i++) {
            uint8_t c = buf[off + i];
            term_putc(c >= 32 && c < 127 ? (char)c : '.');
        }
        term_putc('\n');
    }
}

static void cmd_ps(void) {
    if (!sched_ok) {
        println("The scheduler is not running.");
        return;
    }
    println("  ID  STATE       CPU    WORK  NAME");
    for (uint32_t i = 0; i < MAX_TASKS; i++) {
        const struct task *t = task_slot(i);
        if (!t || t->state == TASK_UNUSED) continue;
        const char *state = task_state_name(t->state);
        print_num_col(t->id, 4);
        term_write("  ");
        term_write(state);
        pad_to(9, slen(state));
        print_num_col(t->cpu_ticks, 6);
        print_num_col(t->work, 8);
        term_write("  ");
        println(t->name);
    }
}

static void cmd_spawn(const char *what) {
    if (!sched_ok) {
        println("The scheduler is not running.");
        return;
    }
    uint32_t id;
    if (streq(what, "worker")) {
        id = task_create("worker", worker_entry, 0);
    } else if (streq(what, "spin")) {
        id = task_create("spin", spin_entry, 0);
    } else {
        println("Usage: spawn worker | spawn spin");
        return;
    }
    if (id == TASK_INVALID) println("Could not start the task (task table or memory is full).");
    else kprintf("Started task %u. Try 'ps'.\n", id);
}

static void cmd_kill(const char *arg) {
    uint32_t id;
    if (!parse_uint(arg, &id)) {
        println("Usage: kill ID   (see 'ps' for the IDs)");
        return;
    }
    if (task_kill(id)) kprintf("Task %u stopped.\n", id);
    else println("No such task, or it can't be stopped (the shell and idle are protected).");
}

/* The names of the programs in /bin. */
static void list_programs(void) {
    struct vfs_dirent d;
    for (uint32_t i = 0; vfs_readdir("/bin", i, &d) == 1; i++) kprintf("  %s\n", d.name);
}

static void report_user_error(enum user_result res) {
    switch (res) {
    case USER_OK:
        break;
    case USER_NO_SUCH_PROGRAM:
        println("No such program. Run 'run' without a name to see the list.");
        break;
    case USER_BAD_EXECUTABLE:
        println("That file is not a valid SlateOS executable (ELF check failed).");
        break;
    case USER_NO_MEMORY:
        println("Not enough memory to start the program.");
        break;
    }
}

/* Start a user program with arguments and wait until it has finished. */
static enum user_result run_program(const char *name, const char *args) {
    uint32_t id = TASK_INVALID;
    task_reap();   /* free the memory of any earlier program first */
    enum user_result res = user_run(name, args, &id);
    if (res != USER_OK) return res;

    while (task_alive(id)) __asm__ volatile("hlt");
    task_reap();
    return USER_OK;
}

static void cmd_run(const char *line) {
    if (!sched_ok) {
        println("The scheduler is not running.");
        return;
    }
    if (!*line) {
        println("Usage: run NAME [ARGUMENTS]. Programs in /bin:");
        list_programs();
        return;
    }
    char name[32];
    const char *args = split_word(line, name, sizeof name);
    report_user_error(run_program(name, args));
}

/* Start a user program and come back right away. */
static void cmd_start(const char *line) {
    if (!sched_ok) {
        println("The scheduler is not running.");
        return;
    }
    if (!*line) {
        println("Usage: start NAME [ARGUMENTS] (runs in the background). Programs in /bin:");
        list_programs();
        return;
    }
    char name[32];
    const char *args = split_word(line, name, sizeof name);

    uint32_t id = TASK_INVALID;
    task_reap();
    enum user_result res = user_run(name, args, &id);
    if (res == USER_OK) kprintf("Started %s as task %u. It runs in the background, see 'ps'.\n", name, id);
    else report_user_error(res);
}

/*
 * A word that is not a built-in command is the name of a program in /bin.
 * A trailing & runs it in the background. Returns false if there is no such program.
 */
static bool try_run_program(const char *name, const char *args) {
    if (!sched_ok) return false;

    char arg_buf[96];
    uint32_t n = 0;
    while (args[n] && n < sizeof arg_buf - 1) {
        arg_buf[n] = args[n];
        n++;
    }
    arg_buf[n] = 0;

    while (n > 0 && arg_buf[n - 1] == ' ') arg_buf[--n] = 0;
    bool background = false;
    if (n > 0 && arg_buf[n - 1] == '&') {
        background = true;
        arg_buf[--n] = 0;
        while (n > 0 && arg_buf[n - 1] == ' ') arg_buf[--n] = 0;
    }

    uint32_t id = TASK_INVALID;
    task_reap();
    enum user_result res = user_run(name, arg_buf, &id);
    if (res == USER_NO_SUCH_PROGRAM) return false;
    if (res != USER_OK) {
        report_user_error(res);
        return true;
    }

    if (background) {
        kprintf("[started %s as task %u]\n", name, id);
    } else {
        while (task_alive(id)) __asm__ volatile("hlt");
        task_reap();
    }
    return true;
}

/* Show what the ELF loader sees in a program's file. */
static void cmd_elfinfo(const char *name) {
    if (!*name) {
        println("Usage: elfinfo NAME. Programs in /bin:");
        list_programs();
        return;
    }
    if (!vfs_ready) {
        println("The file system is not available.");
        return;
    }

    uint8_t *image = 0;
    uint32_t size = 0;
    uint32_t f = irq_save();   /* reading a file uses the heap */
    int r = user_read_program(name, &image, &size);
    irq_restore(f);
    if (r < 0) {
        kprintf("Cannot read %s: %s\n", name, vfs_strerror(r));
        return;
    }

    if (!elf_check(image, size)) {
        println("Not a valid ELF executable for SlateOS.");
    } else {
        const struct elf32_header *h = (const struct elf32_header *)image;
        kprintf("%s: %u bytes, 32-bit ELF executable for i386\n", name, size);
        kprintf("  entry point %p, %u program headers\n", h->entry, (uint32_t)h->phnum);
        for (uint32_t i = 0; i < h->phnum; i++) {
            const struct elf32_phdr *p =
                (const struct elf32_phdr *)(image + h->phoff + i * (uint32_t)h->phentsize);
            kprintf("  header %u: %s, address %p, %u bytes in file, %u bytes in memory\n", i,
                    p->type == PT_LOAD ? "LOAD" : "other", p->vaddr, p->filesz, p->memsz);
        }
    }

    f = irq_save();
    kfree(image);
    irq_restore(f);
}

static void cmd_pagefault(void) {
    volatile uint32_t addr = 0;   /* kept in a variable so the compiler can't see it is null */
    volatile uint32_t *p = (volatile uint32_t *)addr;
    uint32_t v = *p;
    (void)v;
}

static void cmd_reboot(void) {
    println("Rebooting...");
    for (uint32_t i = 0; i < 100000 && (inb(0x64) & 2); i++) {}
    outb(0x64, 0xFE);
    for (;;) __asm__ volatile("hlt");
}

static void cmd_halt(void) {
    println("System halted. You can power off now.");
    for (;;) __asm__ volatile("cli; hlt");
}

static void shell_exec(char *line) {
    while (*line == ' ') line++;
    if (!*line) return;

    char *args = line;
    while (*args && *args != ' ') args++;
    if (*args) {
        *args++ = 0;
        while (*args == ' ') args++;
    }

    if (streq(line, "help")) cmd_help();
    else if (streq(line, "version")) println("SlateOS " SLATEOS_VERSION);
    else if (streq(line, "about")) {
        println("SlateOS - a from-scratch OS, the predecessor of Slate for Nyxian.");
        println("Console first, desktop later.");
    }
    else if (streq(line, "echo")) println(args);
    else if (streq(line, "uptime")) cmd_uptime();
    else if (streq(line, "mem")) cmd_mem();
    else if (streq(line, "memtest")) cmd_memtest();
    else if (streq(line, "disks")) cmd_disks();
    else if (streq(line, "sector")) cmd_sector(args);
    else if (streq(line, "ps")) cmd_ps();
    else if (streq(line, "spawn")) cmd_spawn(args);
    else if (streq(line, "kill")) cmd_kill(args);
    else if (streq(line, "run")) cmd_run(args);
    else if (streq(line, "start")) cmd_start(args);
    else if (streq(line, "elfinfo")) cmd_elfinfo(args);
    else if (streq(line, "clear")) term_clear();
    else if (streq(line, "crash")) __asm__ volatile("ud2");   /* invalid opcode exception */
    else if (streq(line, "pagefault")) cmd_pagefault();
    else if (streq(line, "reboot")) cmd_reboot();
    else if (streq(line, "halt")) cmd_halt();
    else if (try_run_program(line, args)) { /* it was a program, and has run */ }
    else {
        color = C_RED;
        term_write("Unknown command: ");
        println(line);
        color = C_GREY;
        println("Type 'help' for a list of commands.");
    }
}

/* ---------- entry ---------- */

static void ok_prefix(void) {
    color = C_GREEN;
    term_write("[ok] ");
    color = C_GREY;
}

static void ok(const char *msg) {
    ok_prefix();
    println(msg);
}

static void fail(const char *msg) {
    color = C_RED;
    term_write("[FAIL] ");
    color = C_GREY;
    println(msg);
}

static void memory_init(void) {
    if (!pmm_init(boot_magic, mbi)) {
        fail("physical memory manager (no memory map from the bootloader)");
        return;
    }
    ok_prefix();
    kprintf("physical memory manager: %u KiB usable\n", pmm_total_frames() * 4);

    if (!paging_init()) {
        fail("paging");
        return;
    }
    ok_prefix();
    kprintf("paging enabled (identity map up to %u MiB, page 0 unmapped)\n",
            pmm_limit() / (1024 * 1024));

    if (!heap_init()) {
        fail("kernel heap");
        return;
    }
    ok("kernel heap ready");

    if (!memory_selftest()) {
        fail("memory self-test");
        return;
    }
    ok("memory self-test passed (frames, heap, paging)");
    mem_ready = true;
}

static void filesystem_init(void) {
    if (!mem_ready) {
        fail("file system (needs the memory manager)");
        return;
    }
    uint32_t initrd_size = (uint32_t)(initrd_end - initrd_start);
    if (!vfs_init(initrd_start, initrd_size)) {
        fail("initrd (not a valid tar archive)");
        return;
    }
    ok_prefix();
    kprintf("initrd mounted at / (%u entries, %u KiB), ramfs mounted at /tmp\n",
            vfs_file_count(), initrd_size / 1024);

    /* the self-test uses the heap, which is not safe against task switches yet */
    uint32_t f = irq_save();
    bool passed = vfs_selftest();
    irq_restore(f);
    if (!passed) {
        fail("VFS self-test");
        return;
    }
    ok("VFS self-test passed (paths, read-only initrd, writable ramfs, no leaks)");
    vfs_ready = true;
}

/* Find the disks and test them. A machine without a disk is fine: nothing needs one yet. */
static void storage_init(void) {
    if (!mem_ready) {
        fail("storage (needs the memory manager)");
        return;
    }

    uint32_t f = irq_save();
    blk_init();
    irq_restore(f);

    uint32_t n = blk_count();
    if (n == 0) {
        ok("storage: no disks found (that is fine, nothing needs one yet)");
        return;
    }
    for (uint32_t i = 0; i < n; i++) {
        const struct blkdev *d = blk_get(i);
        ok_prefix();
        if (d->is_partition) {
            kprintf("storage: %s %u MiB, partition of type 0x%x\n", d->name, d->sectors / 2048, (uint32_t)d->part_type);
        } else {
            kprintf("storage: %s %u MiB, %s\n", d->name, d->sectors / 2048, d->model);
        }
    }

    f = irq_save();   /* the test uses the heap */
    int r = blk_selftest();
    irq_restore(f);
    if (r == 0) fail("storage self-test");
    else if (r == 1) ok("storage self-test passed (read only: the disk has no scratch marker, so nothing was written)");
    else ok("storage self-test passed (read, write and verify on the scratch sectors)");
}

/* Start two busy tasks and check that both of them get to run while we wait. */
static bool scheduler_selftest(void) {
    uint32_t a = task_create("test-a", spin_entry, 0);
    uint32_t b = task_create("test-b", spin_entry, 0);
    if (a == TASK_INVALID || b == TASK_INVALID) return false;

    uint32_t start = ticks;
    while (ticks - start < 30) __asm__ volatile("hlt");

    uint32_t wa = 0, wb = 0;
    for (uint32_t i = 0; i < MAX_TASKS; i++) {
        const struct task *t = task_slot(i);
        if (t->state == TASK_UNUSED) continue;
        if (t->id == a) wa = t->work;
        if (t->id == b) wb = t->work;
    }

    task_kill(a);
    task_kill(b);
    task_reap();
    return wa > 0 && wb > 0;
}

static void scheduler_start(void) {
    if (!mem_ready) {
        fail("scheduler (needs the memory manager)");
        return;
    }
    sched_init();
    ok("scheduler started (preemptive round robin, 100 Hz)");

    if (!scheduler_selftest()) {
        fail("scheduler self-test");
        return;
    }
    ok("scheduler self-test passed (tasks run in parallel)");
    sched_ok = true;
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/*
 * Check the ELF loader's checks: a good file must be accepted, and files with
 * one thing wrong each must be rejected. The kernel will one day load files
 * written by anybody, so a bad file must never get through.
 */
static bool elf_selftest(void) {
    uint8_t *copy = 0;
    uint32_t size = 0;
    if (user_read_program("hello", &copy, &size) < 0) return false;   /* the file is a fresh copy we may change */
    if (!elf_check(copy, size)) {
        kfree(copy);
        return false;
    }

    /* find the first LOAD segment's program header */
    uint32_t phoff = rd32(copy + 28);                                   /* e_phoff */
    uint32_t phnum = (uint32_t)copy[44] | ((uint32_t)copy[45] << 8);    /* e_phnum */
    uint32_t load = 0;
    for (uint32_t i = 0; i < phnum; i++) {
        if (rd32(copy + phoff + i * 32) == PT_LOAD) {
            load = phoff + i * 32;
            break;
        }
    }
    if (load == 0) {
        kfree(copy);
        return false;
    }

    uint8_t orig_magic = copy[1];
    uint8_t orig_machine = copy[18];
    uint32_t orig_vaddr = rd32(copy + load + 8);
    bool ok = true;

    copy[1] = 'X';                                   /* wrong magic number */
    if (elf_check(copy, size)) ok = false;
    copy[1] = orig_magic;

    if (elf_check(copy, 40)) ok = false;             /* file cut off inside the header */

    copy[18] = 0x28;                                 /* wrong kind of CPU (ARM) */
    if (elf_check(copy, size)) ok = false;
    copy[18] = orig_machine;

    wr32(copy + load + 8, 0x00100000u);              /* a segment that wants to be loaded over kernel memory */
    if (elf_check(copy, size)) ok = false;
    wr32(copy + load + 8, orig_vaddr);

    if (!elf_check(copy, size)) ok = false;          /* everything put back: valid again */

    kfree(copy);
    return ok;
}

/*
 * Run the user programs.
 *   hello     must exit normally and make system calls
 *   evil      tries to read kernel memory and must be stopped by the CPU
 *   counter   twice at the same time: two processes, each in its own address space
 *   libctest  checks the C library, with two command line arguments
 *   filetest  checks the file system calls and the file part of the C library
 *   forktest  checks fork, exec and waitpid
 * Afterwards no memory may be left over.
 */
static bool usermode_selftest(void) {
    uint32_t free_before = pmm_free_frames();

    uint32_t calls_before = syscall_count;
    user_last_exit = -1;
    if (run_program("hello", "") != USER_OK) return false;
    if (user_last_exit != 0 || syscall_count == calls_before) return false;

    uint32_t crashes_before = user_crashes;
    if (run_program("evil", "") != USER_OK) return false;
    if (user_crashes != crashes_before + 1) return false;

    /* two copies of one program at once; the CI checks their output for isolation */
    uint32_t a = TASK_INVALID, b = TASK_INVALID;
    task_reap();
    if (user_run("counter", "", &a) != USER_OK) return false;
    if (user_run("counter", "", &b) != USER_OK) return false;
    while (task_alive(a) || task_alive(b)) __asm__ volatile("hlt");
    task_reap();

    /* the C library: arguments, strings, printf, malloc through sbrk */
    user_last_exit = -1;
    if (run_program("libctest", "alpha beta") != USER_OK) return false;
    if (user_last_exit != 0) return false;

    /* files: open, read, write, directories, seek */
    user_last_exit = -1;
    if (run_program("filetest", "") != USER_OK) return false;
    if (user_last_exit != 0) return false;

    /* programs that start programs: fork, exec, waitpid */
    user_last_exit = -1;
    if (run_program("forktest", "") != USER_OK) return false;
    if (user_last_exit != 0) return false;

    return pmm_free_frames() == free_before;   /* nothing leaked */
}

static void usermode_start(void) {
    if (!vfs_ready) {
        fail("ELF loader (needs the file system)");
        return;
    }
    /* the heap is not safe against task switches yet, so keep interrupts off while testing */
    uint32_t f = irq_save();
    bool elf_ok = elf_selftest();
    irq_restore(f);
    if (!elf_ok) {
        fail("ELF loader self-test");
        return;
    }
    ok("ELF loader self-test passed (good file accepted, 4 kinds of bad file rejected)");

    if (!sched_ok) {
        fail("user mode (needs the scheduler)");
        return;
    }
    if (!usermode_selftest()) {
        fail("user-mode self-test");
        return;
    }
    ok("user-mode self-test passed (programs from /bin, system calls, address spaces, C library, files, fork/exec/wait)");
}

void kernel_main(uint32_t magic, uint32_t mbi_addr) {
    boot_magic = magic;
    mbi = (const uint32_t *)mbi_addr;

    serial_init();
    term_clear();

    color = C_CYAN;
    println("SlateOS " SLATEOS_VERSION " (i686)");
    color = C_GREY;
    println("Console first, desktop later.");
    if (magic != MULTIBOOT_MAGIC) {
        color = C_RED;
        println("Warning: not booted by a Multiboot loader.");
        color = C_GREY;
    }
    println("");

    gdt_init();
    ok("GDT and TSS loaded (kernel and user segments)");
    idt_init();
    ok("IDT loaded (CPU exceptions, IRQs and system calls)");
    pic_init();
    ok("PIC remapped to vectors 32-47");
    timer_init(TIMER_HZ);
    keyboard_init();

    __asm__ volatile("sti");   /* interrupts on */

    uint32_t start = ticks;
    while (ticks - start < 10) __asm__ volatile("hlt");
    ok("timer is ticking (100 Hz)");
    ok("keyboard is interrupt-driven");

    memory_init();
    filesystem_init();
    storage_init();
    scheduler_start();
    usermode_start();

    println("");
    println("Type 'help' for a list of commands.");
    println("");

    char line[128];
    for (;;) {
        if (sched_ok) task_reap();   /* free the stacks of tasks that have finished */
        color = C_GREEN;
        term_write("slate> ");
        color = C_WHITE;
        readline(line, sizeof line);
        color = C_GREY;
        shell_exec(line);
    }
}
