/*
 * SlateOS kernel - phase 2
 *
 * Boots through Multiboot (GRUB, or QEMU -kernel), sets up its own GDT and
 * IDT, handles CPU exceptions and hardware interrupts (timer, keyboard),
 * manages memory (frames, paging, heap, see mem.c), runs several tasks at
 * once with a preemptive scheduler (see task.c) and hosts a tiny built-in
 * shell on a VGA text console plus a serial console.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>
#include "mem.h"
#include "cpu.h"
#include "task.h"

#define SLATEOS_VERSION "0.0.4"
#define MULTIBOOT_MAGIC 0x2BADB002u
#define TIMER_HZ 100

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

static void put_hex32(uint32_t v) {
    term_write("0x");
    for (int i = 28; i >= 0; i -= 4) {
        uint32_t d = (v >> i) & 0xF;
        term_putc((char)(d < 10 ? '0' + d : 'a' + (d - 10)));
    }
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

/* ---------- GDT (segments) ---------- */

struct gdt_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_mid;
    uint8_t  access;
    uint8_t  gran;
    uint8_t  base_high;
} __attribute__((packed));

struct dt_ptr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

static struct gdt_entry gdt[3];
static struct dt_ptr gdt_ptr;

extern void gdt_flush(uint32_t ptr);

static void gdt_set(int i, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran) {
    gdt[i].base_low  = base & 0xFFFF;
    gdt[i].base_mid  = (base >> 16) & 0xFF;
    gdt[i].base_high = (base >> 24) & 0xFF;
    gdt[i].limit_low = limit & 0xFFFF;
    gdt[i].gran      = ((limit >> 16) & 0x0F) | (gran & 0xF0);
    gdt[i].access    = access;
}

static void gdt_init(void) {
    gdt_ptr.limit = sizeof(gdt) - 1;
    gdt_ptr.base  = (uint32_t)&gdt;

    gdt_set(0, 0, 0, 0, 0);                    /* null descriptor */
    gdt_set(1, 0, 0xFFFFFFFF, 0x9A, 0xCF);     /* kernel code, selector 0x08 */
    gdt_set(2, 0, 0xFFFFFFFF, 0x92, 0xCF);     /* kernel data, selector 0x10 */

    gdt_flush((uint32_t)&gdt_ptr);
}

/* ---------- IDT (interrupts) ---------- */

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

static void idt_set(int n, uint32_t handler) {
    idt[n].base_low  = handler & 0xFFFF;
    idt[n].base_high = (handler >> 16) & 0xFFFF;
    idt[n].sel       = 0x08;   /* kernel code segment */
    idt[n].zero      = 0;
    idt[n].flags     = 0x8E;   /* present, ring 0, 32-bit interrupt gate */
}

static void idt_init(void) {
    idt_ptr.limit = sizeof(idt) - 1;
    idt_ptr.base  = (uint32_t)&idt;

    for (int i = 0; i < 48; i++) idt_set(i, isr_stub_table[i]);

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

/* Register state saved by the stubs in interrupt.s (order matters). */
struct regs {
    uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;   /* pushed by pusha */
    uint32_t int_no, err_code;                         /* pushed by the stub */
    uint32_t eip, cs, eflags;                          /* pushed by the CPU */
};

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

/* Called from isr_common in interrupt.s for every interrupt. */
void isr_handler(struct regs *r) {
    if (r->int_no < 32) {
        kernel_panic(r);
    } else if (r->int_no < 48) {
        uint32_t irq = r->int_no - 32;
        pic_eoi(irq);   /* acknowledge first: the handler may switch to another task */
        if (irq_handlers[irq]) irq_handlers[irq]();
    }
}

/* ---------- timer (PIT, IRQ0) ---------- */

static volatile uint32_t ticks = 0;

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
    println("  help         show this list");
    println("  version      show the SlateOS version");
    println("  about        what SlateOS is");
    println("  echo ...     print text");
    println("  uptime       time since boot, from the timer");
    println("  mem          memory and heap usage");
    println("  memtest      run the memory self-test again");
    println("  ps           list tasks");
    println("  spawn WHAT   start a task: worker or spin");
    println("  kill ID      stop a task");
    println("  toolbox      list Slate Toolbox tools (planned)");
    println("  clear        clear the screen");
    println("  crash        trigger a CPU exception on purpose");
    println("  pagefault    read from address 0 (page fault)");
    println("  reboot       restart the machine");
    println("  halt         stop the CPU");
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

static void cmd_pagefault(void) {
    volatile uint32_t addr = 0;   /* kept in a variable so the compiler can't see it is null */
    volatile uint32_t *p = (volatile uint32_t *)addr;
    uint32_t v = *p;
    (void)v;
}

static void cmd_toolbox(void) {
    println("Slate Toolbox - planned tools (not implemented yet):");
    println("  zip  unzip  find  ...");
    println("These arrive in phase 4, once SlateOS can run user programs.");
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
    else if (streq(line, "ps")) cmd_ps();
    else if (streq(line, "spawn")) cmd_spawn(args);
    else if (streq(line, "kill")) cmd_kill(args);
    else if (streq(line, "toolbox")) cmd_toolbox();
    else if (streq(line, "clear")) term_clear();
    else if (streq(line, "crash")) __asm__ volatile("ud2");   /* invalid opcode exception */
    else if (streq(line, "pagefault")) cmd_pagefault();
    else if (streq(line, "reboot")) cmd_reboot();
    else if (streq(line, "halt")) cmd_halt();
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
    ok("GDT loaded");
    idt_init();
    ok("IDT loaded (CPU exceptions and IRQs)");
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
    scheduler_start();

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
