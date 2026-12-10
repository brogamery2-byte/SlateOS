/*
 * printf and friends.
 *
 * All of them are built on one formatting function, vformat, which does not
 * know where the text goes. It calls a small "put one character" function
 * that the caller provides: one version collects characters in a buffer and
 * sends them with a single write system call (printf, fprintf), another stores
 * them in a string (snprintf).
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "usys.h"

typedef void (*put_fn)(void *ctx, char c);

/* Write v in the given base into out, most significant digit first. Returns the length. */
static int utoa(char *out, uint32_t v, uint32_t base, bool upper) {
    char tmp[32];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v) {
        uint32_t d = v % base;
        tmp[n++] = (char)(d < 10 ? '0' + d : (upper ? 'A' : 'a') + (d - 10));
        v /= base;
    }
    for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    return n;
}

static int vformat(put_fn put, void *ctx, const char *fmt, va_list ap) {
    int count = 0;

    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            put(ctx, *fmt);
            count++;
            continue;
        }
        fmt++;

        /* flags: - (left align) and 0 (pad with zeros), then the minimum width */
        bool left = false, zero = false;
        for (;; fmt++) {
            if (*fmt == '-') left = true;
            else if (*fmt == '0') zero = true;
            else break;
        }
        int width = 0;
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        if (*fmt == 'l') fmt++;   /* long is 32 bits here, the same as int */

        char tmp[34];
        const char *body = tmp;
        int len = 0;
        bool negative = false;
        bool prefix = false;      /* the 0x of %p */

        switch (*fmt) {
        case 'd':
        case 'i': {
            int v = va_arg(ap, int);
            negative = v < 0;
            len = utoa(tmp, negative ? (uint32_t)0 - (uint32_t)v : (uint32_t)v, 10, false);
            break;
        }
        case 'u':
            len = utoa(tmp, va_arg(ap, uint32_t), 10, false);
            break;
        case 'x':
            len = utoa(tmp, va_arg(ap, uint32_t), 16, false);
            break;
        case 'X':
            len = utoa(tmp, va_arg(ap, uint32_t), 16, true);
            break;
        case 'p':
            len = utoa(tmp, (uint32_t)va_arg(ap, void *), 16, false);
            prefix = true;
            break;
        case 'c':
            tmp[0] = (char)va_arg(ap, int);
            len = 1;
            break;
        case 's':
            body = va_arg(ap, const char *);
            if (!body) body = "(null)";
            len = (int)strlen(body);
            zero = false;
            break;
        case '%':
            tmp[0] = '%';
            len = 1;
            break;
        case 0:
            return count;   /* the format ended right after a % */
        default:
            tmp[0] = '%';
            tmp[1] = *fmt;
            len = 2;
            break;
        }

        int total = len + (negative ? 1 : 0) + (prefix ? 2 : 0);
        int pad = width > total ? width - total : 0;

        if (!left && !zero) for (int i = 0; i < pad; i++) { put(ctx, ' '); count++; }
        if (negative) { put(ctx, '-'); count++; }
        if (prefix) { put(ctx, '0'); put(ctx, 'x'); count += 2; }
        if (!left && zero) for (int i = 0; i < pad; i++) { put(ctx, '0'); count++; }
        for (int i = 0; i < len; i++) put(ctx, body[i]);
        count += len;
        if (left) for (int i = 0; i < pad; i++) { put(ctx, ' '); count++; }
    }
    return count;
}

/* ---- printf and fprintf: collect output and send it with one write ---- */

struct outbuf {
    int fd;
    char data[512];
    int len;
};

static void out_flush(struct outbuf *o) {
    if (o->len > 0) sys_write(o->fd, o->data, (uint32_t)o->len);
    o->len = 0;
}

static void out_put(void *ctx, char c) {
    struct outbuf *o = ctx;
    if (o->len == (int)sizeof o->data) out_flush(o);
    o->data[o->len++] = c;
}

int vfprintf(FILE *f, const char *fmt, va_list ap) {
    struct outbuf o;
    o.fd = f->fd;
    o.len = 0;
    int n = vformat(out_put, &o, fmt, ap);
    out_flush(&o);   /* one write for a short line, so it can't be mixed with other programs' output */
    return n;
}

int fprintf(FILE *f, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vfprintf(f, fmt, ap);
    va_end(ap);
    return n;
}

int vprintf(const char *fmt, va_list ap) {
    return vfprintf(stdout, fmt, ap);
}

int printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vfprintf(stdout, fmt, ap);
    va_end(ap);
    return n;
}

/* ---- snprintf: write into a string ---- */

struct strbuf {
    char *dst;
    size_t size;
    size_t pos;   /* how many characters the full output has, even those that did not fit */
};

static void str_put(void *ctx, char c) {
    struct strbuf *s = ctx;
    if (s->size > 0 && s->pos + 1 < s->size) s->dst[s->pos] = c;
    s->pos++;
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap) {
    struct strbuf s = { buf, size, 0 };
    vformat(str_put, &s, fmt, ap);
    if (size > 0) buf[s.pos < size ? s.pos : size - 1] = 0;   /* always end the string */
    return (int)s.pos;
}

int snprintf(char *buf, size_t size, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

int sprintf(char *buf, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, 0x7FFFFFFF, fmt, ap);
    va_end(ap);
    return n;
}

/* ---- characters ---- */

int putchar(int c) {
    char ch = (char)c;
    sys_write(1, &ch, 1);
    return c;
}

int puts(const char *s) {
    /* one write, so the line stays in one piece */
    char line[256];
    size_t n = strlen(s);
    if (n > sizeof line - 1) n = sizeof line - 1;
    memcpy(line, s, n);
    line[n++] = '\n';
    sys_write(1, line, (uint32_t)n);
    return 0;
}

int getchar(void) {
    return sys_getchar();
}

int read_line(char *buf, int size) {
    int n = 0;
    for (;;) {
        int c = getchar();
        if (c == '\n') {
            putchar('\n');
            break;
        }
        if (c == 8 || c == 127) {   /* backspace */
            if (n > 0) {
                n--;
                putchar('\b');
            }
            continue;
        }
        if (c >= 32 && c < 127 && n + 1 < size) {
            buf[n++] = (char)c;
            putchar(c);
        }
    }
    buf[n] = 0;
    return n;
}
