/* Count lines, words and bytes in files, like the Unix wc command. Try: wc /etc/motd */
#include <stdio.h>
#include <ctype.h>

int main(int argc, char **argv) {
    if (argc < 2) {
        puts("usage: wc FILE...");
        return 1;
    }

    int status = 0;
    unsigned total_lines = 0, total_words = 0, total_bytes = 0;

    for (int i = 1; i < argc; i++) {
        FILE *f = fopen(argv[i], "r");
        if (!f) {
            printf("wc: cannot open %s\n", argv[i]);
            status = 1;
            continue;
        }

        unsigned lines = 0, words = 0, bytes = 0;
        int in_word = 0;
        int c;
        while ((c = fgetc(f)) != EOF) {
            bytes++;
            if (c == '\n') lines++;
            if (isspace(c)) {
                in_word = 0;
            } else if (!in_word) {
                in_word = 1;
                words++;
            }
        }
        fclose(f);

        printf("%7u %7u %7u %s\n", lines, words, bytes, argv[i]);
        total_lines += lines;
        total_words += words;
        total_bytes += bytes;
    }

    if (argc > 2) printf("%7u %7u %7u total\n", total_lines, total_words, total_bytes);
    return status;
}
