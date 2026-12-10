#ifndef LIBC_STDIO_H
#define LIBC_STDIO_H

#include <stdarg.h>
#include <stddef.h>

#define EOF (-1)

/* An open file with a small read buffer. */
typedef struct FILE {
    int fd;
    int eof;
    int error;
    int rpos;                  /* next unread byte in rbuf */
    int rlen;                  /* how many bytes rbuf holds */
    unsigned char rbuf[512];
} FILE;

extern FILE __std_files[3];
#define stdin  (&__std_files[0])
#define stdout (&__std_files[1])
#define stderr (&__std_files[2])

/* formatted output */
int printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int vprintf(const char *fmt, va_list ap);
int fprintf(FILE *f, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
int vfprintf(FILE *f, const char *fmt, va_list ap);
int snprintf(char *buf, size_t size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int sprintf(char *buf, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* the console */
int puts(const char *s);       /* prints s and a newline */
int putchar(int c);
int getchar(void);             /* waits for a key and returns it */

/* SlateOS extension: read a line from the keyboard into buf, echoing what is typed and
   handling backspace. Returns the length. The newline is not stored. */
int read_line(char *buf, int size);

/* files. Modes: "r" read, "w" write (empties the file), "a" append; add "+" for both. */
FILE  *fopen(const char *path, const char *mode);
int    fclose(FILE *f);
size_t fread(void *buf, size_t size, size_t count, FILE *f);
size_t fwrite(const void *buf, size_t size, size_t count, FILE *f);
int    fgetc(FILE *f);
int    fputc(int c, FILE *f);
char  *fgets(char *buf, int size, FILE *f);
int    fputs(const char *s, FILE *f);
int    feof(FILE *f);
int    ferror(FILE *f);
int    remove(const char *path);

#endif
