#ifndef LIBC_STDLIB_H
#define LIBC_STDLIB_H

#include <stddef.h>

void *malloc(size_t size);
void *calloc(size_t count, size_t size);
void *realloc(void *ptr, size_t size);
void  free(void *ptr);

int  atoi(const char *s);
int  abs(int v);
void qsort(void *base, size_t count, size_t size, int (*compare)(const void *, const void *));

int  rand(void);               /* a number from 0 to 32767 */
void srand(unsigned int seed);

void exit(int code) __attribute__((noreturn));

#endif
