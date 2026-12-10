/* List a directory, like the Unix ls command. Try: ls /   ls /bin   ls /tmp */
#include <stdio.h>
#include <dirent.h>
#include <sys/stat.h>

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "/";

    struct stat st;
    if (stat(path, &st) < 0) {
        printf("ls: cannot access %s\n", path);
        return 1;
    }
    if (!st.st_isdir) {
        printf("%s  %u bytes\n", path, st.st_size);
        return 0;
    }

    DIR *d = opendir(path);
    if (!d) {
        printf("ls: cannot open %s\n", path);
        return 1;
    }
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_isdir) printf("%-20s <dir>\n", e->d_name);
        else printf("%-20s %u\n", e->d_name, e->d_size);
    }
    closedir(d);
    return 0;
}
