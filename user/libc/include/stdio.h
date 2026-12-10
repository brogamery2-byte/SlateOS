#ifndef LIBC_STDIO_H
#define LIBC_STDIO_H

#include <stdarg.h>
#include <stddef.h>

int printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int vprintf(const char *fmt, va_list ap);
int snprintf(char *buf, size_t size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int sprintf(char *buf, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

int puts(const char *s);       /* prints s and a newline */
int putchar(int c);
int getchar(void);             /* waits for a key and returns it */

/* SlateOS extension: read a line from the keyboard into buf, echoing what is typed and
   handling backspace. Returns the length. The newline is not stored. */
int read_line(char *buf, int size);

#endif
