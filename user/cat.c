/* Print files, like the Unix cat command. Try: cat /etc/motd */
#include <stdio.h>

int main(int argc, char **argv) {
    if (argc < 2) {
        puts("usage: cat FILE...");
        return 1;
    }

    int status = 0;
    for (int i = 1; i < argc; i++) {
        FILE *f = fopen(argv[i], "r");
        if (!f) {
            printf("cat: cannot open %s\n", argv[i]);
            status = 1;
            continue;
        }
        char buf[256];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) fwrite(buf, 1, n, stdout);
        fclose(f);
    }
    return status;
}
