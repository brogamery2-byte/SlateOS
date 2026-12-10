/* Delete files and empty directories. Only /tmp can be changed. */
#include <stdio.h>

int main(int argc, char **argv) {
    if (argc < 2) {
        puts("usage: rm FILE...");
        return 1;
    }

    int status = 0;
    for (int i = 1; i < argc; i++) {
        if (remove(argv[i]) < 0) {
            printf("rm: cannot remove %s\n", argv[i]);
            status = 1;
        }
    }
    return status;
}
