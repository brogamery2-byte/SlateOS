/*
 * SlateOS kernel - stage 0
 *
 * Boots through Multiboot (GRUB, or QEMU -kernel), brings up a VGA text
 * console plus a serial console, and runs a tiny built-in shell.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define SLATEOS_VERSION "0.0.1"
#define MULTIBOOT_MAGIC 0x2BADB002u

/* ---------- port I/O ---------- */

static inline void outb(uint16_t port, uint8_t val) {
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t ret;
    __asm__ volatile("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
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

/* ---------- input: PS/2 keyboard and serial ---------- */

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

static char getc_blocking(void) {
    static bool shift = false;
    for (;;) {
        int s = serial_getc_nb();
        if (s >= 0) {
            if (s == 13) return 10;
            if (s == 127) return 8;
            return (char)s;
        }

        if (!(inb(0x64) & 1)) {
            __asm__ volatile("pause");
            continue;
        }

        uint8_t sc = inb(0x60);
        if (sc == 0x2A || sc == 0x36) { shift = true;  continue; }
        if (sc == 0xAA || sc == 0xB6) { shift = false; continue; }
        if (sc & 0x80) continue;   /* key release or extended prefix */

        char c = shift ? keymap_shift[sc] : keymap[sc];
        if (c) return c;
    }
}

/* ---------- tiny shell ---------- */

static uint32_t boot_magic;
static const uint32_t *mbi;

static bool streq(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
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
    println("  help      show this list");
    println("  version   show the SlateOS version");
    println("  about     what SlateOS is");
    println("  echo ...  print text");
    println("  mem       show memory reported by the bootloader");
    println("  toolbox   list Slate Toolbox tools (planned)");
    println("  clear     clear the screen");
    println("  reboot    restart the machine");
    println("  halt      stop the CPU");
}

static void cmd_mem(void) {
    if (boot_magic != MULTIBOOT_MAGIC || !(mbi[0] & 1)) {
        println("No memory info from the bootloader.");
        return;
    }
    term_write("Lower memory: ");
    term_dec(mbi[1]);
    println(" KiB");
    term_write("Upper memory: ");
    term_dec(mbi[2]);
    println(" KiB");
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
    else if (streq(line, "mem")) cmd_mem();
    else if (streq(line, "toolbox")) cmd_toolbox();
    else if (streq(line, "clear")) term_clear();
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
    println("Type 'help' for a list of commands.");
    term_putc('\n');

    char line[128];
    for (;;) {
        color = C_GREEN;
        term_write("slate> ");
        color = C_WHITE;
        readline(line, sizeof line);
        color = C_GREY;
        shell_exec(line);
    }
}
