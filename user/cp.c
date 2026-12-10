/* Copy a file, like the Unix cp command. Try: cp /etc/motd /tmp/motd */
#include <stdio.h>

int main(int argc, char **argv) {
    if (argc != 3) {
        puts("usage: cp SOURCE DESTINATION");
        return 1;
    }

    FILE *in = fopen(argv[1], "r");
    if (!in) {
        printf("cp: cannot open %s\n", argv[1]);
        return 1;
    }
    FILE *out = fopen(argv[2], "w");
    if (!out) {
        printf("cp: cannot create %s\n", argv[2]);
        fclose(in);
        return 1;
    }

    char buf[512];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) fwrite(buf, 1, n, out);

    fclose(in);
    fclose(out);
    return 0;
}
