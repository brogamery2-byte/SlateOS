/* Write the words after the file name into a file. Try: write /tmp/note.txt hello world */
#include <stdio.h>

int main(int argc, char **argv) {
    if (argc < 2) {
        puts("usage: write FILE [WORDS...]");
        return 1;
    }

    FILE *f = fopen(argv[1], "w");
    if (!f) {
        printf("write: cannot create %s\n", argv[1]);
        return 1;
    }
    for (int i = 2; i < argc; i++) {
        if (i > 2) fputc(' ', f);
        fputs(argv[i], f);
    }
    fputc('\n', f);
    fclose(f);
    return 0;
}
