/*
 * stdlib: memory allocation and a few helpers.
 *
 * malloc works like the kernel's heap (see mem.c): a list of blocks, each
 * with a small header, first fit, split on allocation, merge on free. The
 * difference is where the memory comes from. A user program asks the kernel
 * for more with the sbrk system call.
 */
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <slateos.h>
#include "usys.h"

#define HEAP_MAGIC 0x4D414C43u

struct block {
    uint32_t magic;
    uint32_t size;          /* bytes of payload after the header */
    uint32_t free;
    struct block *next;
};

#define HDR ((uint32_t)sizeof(struct block))

static struct block *head = NULL;
static struct block *tail = NULL;

/* Get more memory from the kernel and add it as a free block. */
static bool grow(uint32_t need) {
    uint32_t bytes = (need + HDR + 4095u) & ~4095u;   /* ask for whole pages */
    void *p = sbrk((int)bytes);
    if (p == (void *)-1) return false;

    /* the new memory starts exactly where the last block ends */
    if (tail && tail->free) {
        tail->size += bytes;
    } else {
        struct block *b = p;
        b->magic = HEAP_MAGIC;
        b->size = bytes - HDR;
        b->free = 1;
        b->next = NULL;
        if (tail) tail->next = b;
        else head = b;
        tail = b;
    }
    return true;
}

void *malloc(size_t size) {
    if (size == 0 || size > 0x10000000u) return NULL;
    uint32_t want = ((uint32_t)size + 15u) & ~15u;   /* keep payloads 16-byte aligned */

    for (;;) {
        for (struct block *b = head; b; b = b->next) {
            if (!b->free || b->size < want) continue;

            if (b->size >= want + HDR + 16) {   /* split off what we don't need */
                struct block *rest = (struct block *)((uint8_t *)(b + 1) + want);
                rest->magic = HEAP_MAGIC;
                rest->size = b->size - want - HDR;
                rest->free = 1;
                rest->next = b->next;
                b->size = want;
                b->next = rest;
                if (tail == b) tail = rest;
            }
            b->free = 0;
            return b + 1;
        }
        if (!grow(want)) return NULL;
    }
}

void free(void *ptr) {
    if (!ptr) return;
    struct block *b = (struct block *)ptr - 1;
    if (b->magic != HEAP_MAGIC || b->free) return;   /* not from malloc, or freed twice */
    b->free = 1;

    /* merge neighbouring free blocks */
    for (struct block *c = head; c && c->next; ) {
        if (c->free && c->next->free) {
            struct block *gone = c->next;
            c->size += HDR + gone->size;
            c->next = gone->next;
            if (tail == gone) tail = c;
        } else {
            c = c->next;
        }
    }
}

void *calloc(size_t count, size_t size) {
    if (size != 0 && count > 0x10000000u / size) return NULL;   /* the multiplication would overflow */
    size_t total = count * size;
    void *p = malloc(total);
    if (p) memset(p, 0, total);
    return p;
}

void *realloc(void *ptr, size_t size) {
    if (!ptr) return malloc(size);
    if (size == 0) {
        free(ptr);
        return NULL;
    }
    struct block *b = (struct block *)ptr - 1;
    if (b->magic != HEAP_MAGIC || b->free) return NULL;
    if (b->size >= size) return ptr;   /* it already fits */

    void *fresh = malloc(size);
    if (!fresh) return NULL;
    memcpy(fresh, ptr, b->size);
    free(ptr);
    return fresh;
}

int atoi(const char *s) {
    while (*s == ' ' || (*s >= 9 && *s <= 13)) s++;
    int sign = 1;
    if (*s == '-') {
        sign = -1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    int v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        s++;
    }
    return sign * v;
}

int abs(int v) {
    return v < 0 ? -v : v;
}

/* Insertion sort. Simple and fine for short lists; it works on elements of any size. */
void qsort(void *base, size_t count, size_t size, int (*compare)(const void *, const void *)) {
    unsigned char *a = base;
    for (size_t i = 1; i < count; i++) {
        for (size_t j = i; j > 0; j--) {
            unsigned char *x = a + (j - 1) * size;
            unsigned char *y = a + j * size;
            if (compare(x, y) <= 0) break;
            for (size_t k = 0; k < size; k++) {   /* swap the two elements */
                unsigned char t = x[k];
                x[k] = y[k];
                y[k] = t;
            }
        }
    }
}

static unsigned int rand_state = 1;

void srand(unsigned int seed) {
    rand_state = seed;
}

int rand(void) {
    rand_state = rand_state * 1103515245u + 12345u;
    return (int)((rand_state >> 16) & 0x7FFF);
}

void exit(int code) {
    sys_exit(code);
}
