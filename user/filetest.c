/*
 * A test of the file system and the file part of the C library, run by the
 * kernel at boot. It reads from the initial ramdisk, writes and reads back
 * files in /tmp, checks that the ramdisk can't be changed, lists a directory
 * and uses lseek. It returns 0 if everything works.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>

static int failures = 0;

#define CHECK(cond) do { if (!(cond)) { printf("CHECK FAILED: %s (line %d)\n", #cond, __LINE__); failures++; } } while (0)

int main(void) {
    char line[128];
    struct stat st;

    /* read a file that is part of the initial ramdisk */
    FILE *f = fopen("/etc/motd", "r");
    CHECK(f != NULL);
    if (f) {
        CHECK(fgets(line, sizeof line, f) != NULL);
        CHECK(strcmp(line, "Welcome to SlateOS.\n") == 0);
        fclose(f);
    }
    CHECK(fopen("/etc/does-not-exist", "r") == NULL);
    CHECK(fopen("/etc/new-file", "w") == NULL);    /* the ramdisk is read-only */
    CHECK(stat("/bin/ls", &st) == 0 && st.st_size > 100 && !st.st_isdir);

    /* write a file, read it back, add to it */
    f = fopen("/tmp/filetest.txt", "w");
    CHECK(f != NULL);
    if (f) {
        for (int i = 1; i <= 3; i++) fprintf(f, "line %d\n", i);
        fputs("last line\n", f);
        fclose(f);
    }

    f = fopen("/tmp/filetest.txt", "r");
    CHECK(f != NULL);
    if (f) {
        CHECK(fgets(line, sizeof line, f) != NULL && strcmp(line, "line 1\n") == 0);
        CHECK(fgets(line, sizeof line, f) != NULL && strcmp(line, "line 2\n") == 0);
        CHECK(fgets(line, sizeof line, f) != NULL && strcmp(line, "line 3\n") == 0);
        CHECK(fgets(line, sizeof line, f) != NULL && strcmp(line, "last line\n") == 0);
        CHECK(fgets(line, sizeof line, f) == NULL);
        CHECK(feof(f));
        fclose(f);
    }

    f = fopen("/tmp/filetest.txt", "a");
    CHECK(f != NULL);
    if (f) {
        fprintf(f, "appended %s\n", "text");
        fclose(f);
    }
    CHECK(stat("/tmp/filetest.txt", &st) == 0);
    CHECK(st.st_size == strlen("line 1\nline 2\nline 3\nlast line\nappended text\n"));
    CHECK(!st.st_isdir);

    /* directories */
    CHECK(mkdir("/tmp/ft-dir") == 0);
    CHECK(mkdir("/tmp/ft-dir") < 0);               /* exists already */
    f = fopen("/tmp/ft-dir/inner.txt", "w");
    CHECK(f != NULL);
    if (f) {
        fputs("x", f);
        fclose(f);
    }

    int saw_file = 0, saw_dir = 0;
    DIR *d = opendir("/tmp");
    CHECK(d != NULL);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (strcmp(e->d_name, "filetest.txt") == 0 && !e->d_isdir) saw_file = 1;
            if (strcmp(e->d_name, "ft-dir") == 0 && e->d_isdir) saw_dir = 1;
        }
        closedir(d);
    }
    CHECK(saw_file && saw_dir);

    /* a bigger file, and lseek */
    int fd = open("/tmp/ft-big", O_RDWR | O_CREAT);
    CHECK(fd >= 0);
    if (fd >= 0) {
        unsigned char block[256];
        for (int i = 0; i < 256; i++) block[i] = (unsigned char)i;
        int wrote_all = 1;
        for (int i = 0; i < 100; i++) {
            if (write(fd, block, sizeof block) != (int)sizeof block) wrote_all = 0;
        }
        CHECK(wrote_all);
        CHECK(lseek(fd, 0, SEEK_END) == 25600);
        CHECK(lseek(fd, 1000, SEEK_SET) == 1000);
        unsigned char got[4];
        CHECK(read(fd, got, 4) == 4);
        CHECK(got[0] == 1000 % 256 && got[3] == 1003 % 256);
        close(fd);
    }

    /* clean up */
    CHECK(remove("/tmp/filetest.txt") == 0);
    CHECK(remove("/tmp/ft-big") == 0);
    CHECK(remove("/tmp/ft-dir/inner.txt") == 0);
    CHECK(remove("/tmp/ft-dir") == 0);
    CHECK(stat("/tmp/filetest.txt", &st) < 0);

    if (failures == 0) puts("file self-test passed");
    else printf("file self-test FAILED: %d checks\n", failures);
    return failures ? 1 : 0;
}
