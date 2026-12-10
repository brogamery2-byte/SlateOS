/*
 * Files: fopen and friends, built on open/read/write/close, plus the
 * directory and stat functions. Everything here is a thin layer over the
 * file system calls.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include "usys.h"

/* stdin, stdout and stderr are file descriptors 0, 1 and 2 */
FILE __std_files[3] = { { .fd = 0 }, { .fd = 1 }, { .fd = 2 } };

/* ---- file descriptors. Any error becomes -1. ---- */

int open(const char *path, int flags) {
    int r = sys_open(path, flags);
    return r < 0 ? -1 : r;
}

int read(int fd, void *buf, unsigned int count) {
    int r = sys_read(fd, buf, count);
    return r < 0 ? -1 : r;
}

int write(int fd, const void *buf, unsigned int count) {
    int r = sys_write(fd, buf, count);
    return r < 0 ? -1 : r;
}

int close(int fd) {
    return sys_close(fd) < 0 ? -1 : 0;
}

int lseek(int fd, int offset, int whence) {
    int r = sys_lseek(fd, offset, whence);
    return r < 0 ? -1 : r;
}

int unlink(const char *path) {
    return sys_unlink(path) < 0 ? -1 : 0;
}

int mkdir(const char *path) {
    return sys_mkdir(path) < 0 ? -1 : 0;
}

int stat(const char *path, struct stat *st) {
    struct sys_stat s;
    if (sys_stat(path, &s) < 0) return -1;
    st->st_size = s.size;
    st->st_isdir = (int)s.is_dir;
    return 0;
}

int remove(const char *path) {
    return unlink(path);
}

/* ---- FILE ---- */

FILE *fopen(const char *path, const char *mode) {
    int plus = strchr(mode, '+') != NULL;
    int flags;
    if (mode[0] == 'r') flags = plus ? O_RDWR : O_RDONLY;
    else if (mode[0] == 'w') flags = (plus ? O_RDWR : O_WRONLY) | O_CREAT | O_TRUNC;
    else if (mode[0] == 'a') flags = (plus ? O_RDWR : O_WRONLY) | O_CREAT | O_APPEND;
    else return NULL;

    int fd = open(path, flags);
    if (fd < 0) return NULL;

    FILE *f = malloc(sizeof *f);
    if (!f) {
        close(fd);
        return NULL;
    }
    memset(f, 0, sizeof *f);
    f->fd = fd;
    return f;
}

int fclose(FILE *f) {
    if (f->fd < 3) return 0;   /* the console stays open */
    int r = close(f->fd);
    free(f);
    return r;
}

int fgetc(FILE *f) {
    if (f->rpos >= f->rlen) {   /* the buffer is empty: read the next piece */
        int n = read(f->fd, f->rbuf, sizeof f->rbuf);
        if (n < 0) {
            f->error = 1;
            return EOF;
        }
        if (n == 0) {
            f->eof = 1;
            return EOF;
        }
        f->rpos = 0;
        f->rlen = n;
    }
    return f->rbuf[f->rpos++];
}

size_t fread(void *buf, size_t size, size_t count, FILE *f) {
    unsigned char *p = buf;
    size_t total = size * count;
    size_t done = 0;
    while (done < total) {
        int c = fgetc(f);
        if (c == EOF) break;
        p[done++] = (unsigned char)c;
    }
    return size ? done / size : 0;
}

size_t fwrite(const void *buf, size_t size, size_t count, FILE *f) {
    const char *p = buf;
    size_t total = size * count;
    size_t done = 0;
    while (done < total) {
        size_t chunk = total - done;
        if (chunk > 1024) chunk = 1024;
        int n = write(f->fd, p + done, (unsigned int)chunk);
        if (n <= 0) {
            f->error = 1;
            break;
        }
        done += (size_t)n;
    }
    return size ? done / size : 0;
}

int fputc(int c, FILE *f) {
    char ch = (char)c;
    return write(f->fd, &ch, 1) == 1 ? c : EOF;
}

int fputs(const char *s, FILE *f) {
    size_t n = strlen(s);
    return fwrite(s, 1, n, f) == n ? 0 : EOF;
}

/* Read a line, including the newline, into buf. NULL at the end of the file. */
char *fgets(char *buf, int size, FILE *f) {
    int n = 0;
    while (n + 1 < size) {
        int c = fgetc(f);
        if (c == EOF) break;
        buf[n++] = (char)c;
        if (c == '\n') break;
    }
    if (n == 0) return NULL;
    buf[n] = 0;
    return buf;
}

int feof(FILE *f) {
    return f->eof;
}

int ferror(FILE *f) {
    return f->error;
}

/* ---- directories ---- */

DIR *opendir(const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;

    DIR *d = malloc(sizeof *d);
    if (!d) {
        close(fd);
        return NULL;
    }
    d->fd = fd;
    d->index = 0;
    return d;
}

struct dirent *readdir(DIR *d) {
    struct sys_dirent sd;
    if (sys_readdir(d->fd, (uint32_t)d->index, &sd) != 1) return NULL;
    d->index++;

    strncpy(d->entry.d_name, sd.name, sizeof d->entry.d_name - 1);
    d->entry.d_name[sizeof d->entry.d_name - 1] = 0;
    d->entry.d_isdir = (int)sd.is_dir;
    d->entry.d_size = sd.size;
    return &d->entry;
}

int closedir(DIR *d) {
    close(d->fd);
    free(d);
    return 0;
}
