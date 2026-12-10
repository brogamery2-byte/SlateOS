/*
 * A test of the C library, run by the kernel at boot with two arguments
 * (alpha beta). It checks the string functions, printf, malloc and sbrk and
 * the other helpers. It returns 0 if everything works.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <slateos.h>

static int failures = 0;

#define CHECK(cond) do { if (!(cond)) { printf("CHECK FAILED: %s (line %d)\n", #cond, __LINE__); failures++; } } while (0)

static int compare_ints(const void *a, const void *b) {
    int x = *(const int *)a;
    int y = *(const int *)b;
    return (x > y) - (x < y);
}

/* are the first n bytes all equal to value? */
static int all_equal(const unsigned char *p, int n, int value) {
    for (int i = 0; i < n; i++) {
        if (p[i] != value) return 0;
    }
    return 1;
}

int main(int argc, char **argv) {
    /* command line arguments */
    printf("libctest: %d arguments\n", argc);
    for (int i = 0; i < argc; i++) printf("  argv[%d] = '%s'\n", i, argv[i]);
    CHECK(argc == 3);
    if (argc == 3) {
        CHECK(strcmp(argv[0], "libctest") == 0);
        CHECK(strcmp(argv[1], "alpha") == 0);
        CHECK(strcmp(argv[2], "beta") == 0);
        CHECK(argv[3] == NULL);
    }

    /* string functions */
    char buf[64];
    strcpy(buf, "Slate");
    strcat(buf, "OS");
    CHECK(strlen(buf) == 7);
    CHECK(strcmp(buf, "SlateOS") == 0);
    CHECK(strcmp("abc", "abd") < 0);
    CHECK(strncmp("abcdef", "abcxyz", 3) == 0);
    CHECK(strchr(buf, 'O') == buf + 5);
    CHECK(strrchr(buf, 'S') == buf + 6);
    CHECK(strstr(buf, "ateO") == buf + 2);
    CHECK(strchr(buf, 'Q') == NULL);

    char copy[16];
    memcpy(copy, "0123456789", 11);
    memmove(copy + 2, copy, 8);   /* the two areas overlap */
    CHECK(strncmp(copy, "0101234567", 10) == 0);
    memset(buf, 'x', 8);
    CHECK(buf[0] == 'x' && buf[7] == 'x');
    CHECK(memcmp("abc", "abd", 3) < 0);

    /* ctype */
    CHECK(isdigit('7') && !isdigit('x'));
    CHECK(isalpha('z') && isspace(' '));
    CHECK(toupper('a') == 'A' && tolower('Q') == 'q');

    /* printf formats */
    snprintf(buf, sizeof buf, "%d|%5d|%-5d|%05d|%x|%X|%c|%s|%u|%%", -42, 42, 42, 42, 255, 255, 'Z', "hi", 4000000000u);
    CHECK(strcmp(buf, "-42|   42|42   |00042|ff|FF|Z|hi|4000000000|%") == 0);

    char small[8];
    int wanted = snprintf(small, sizeof small, "%s", "0123456789");
    CHECK(wanted == 10);                       /* how long it would have been */
    CHECK(strcmp(small, "0123456") == 0);      /* what fitted, with the end marker */

    /* numbers and sorting */
    CHECK(atoi("  -123abc") == -123);
    CHECK(abs(-5) == 5);
    int numbers[8] = { 5, 2, 9, 1, 7, 3, 8, 3 };
    qsort(numbers, 8, sizeof numbers[0], compare_ints);
    int sorted = 1;
    for (int i = 1; i < 8; i++) {
        if (numbers[i - 1] > numbers[i]) sorted = 0;
    }
    CHECK(sorted);
    CHECK(numbers[0] == 1 && numbers[7] == 9);

    srand(7);
    int r1 = rand();
    srand(7);
    CHECK(rand() == r1);                       /* the same seed gives the same numbers */

    /* malloc, free, calloc, realloc */
    void *heap_start = sbrk(0);
    int *a = malloc(100 * sizeof(int));
    unsigned char *b = malloc(5000);
    unsigned char *c = calloc(64, 4);
    CHECK(a != NULL && b != NULL && c != NULL);
    if (a && b && c) {
        CHECK((unsigned char *)a != b && b != c);
        for (int i = 0; i < 100; i++) a[i] = i * i;
        memset(b, 0xB2, 5000);
        int squares_ok = 1;
        for (int i = 0; i < 100; i++) {
            if (a[i] != i * i) squares_ok = 0;
        }
        CHECK(squares_ok);
        CHECK(all_equal(b, 5000, 0xB2));
        CHECK(all_equal(c, 256, 0));            /* calloc gives zeroed memory */

        unsigned char *bigger = realloc(c, 2000);
        CHECK(bigger != NULL && all_equal(bigger, 256, 0));   /* realloc keeps the old contents */
        free(bigger);
    }
    free(b);
    free(a);

    /* a big allocation makes the heap grow through the sbrk system call */
    unsigned char *big = malloc(300 * 1024);
    CHECK(big != NULL);
    if (big) {
        memset(big, 0x5A, 300 * 1024);
        CHECK(all_equal(big, 300 * 1024, 0x5A));
        free(big);
    }
    CHECK(sbrk(0) != heap_start);

    /* after free, similar memory is reused: the heap does not grow again */
    void *heap_end = sbrk(0);
    unsigned char *again = malloc(200 * 1024);
    CHECK(again != NULL);
    CHECK(sbrk(0) == heap_end);
    free(again);

    if (failures == 0) puts("libc self-test passed");
    else printf("libc self-test FAILED: %d checks\n", failures);
    return failures ? 1 : 0;
}
