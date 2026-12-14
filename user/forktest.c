/*
 * A test of fork, exec and waitpid, run by the kernel at boot. It makes
 * children, changes things in them, replaces their programs, collects their
 * exit codes and checks that the copies really are separate. It returns 0 if
 * everything works.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <slateos.h>

static int failures = 0;

#define CHECK(cond) do { if (!(cond)) { printf("CHECK FAILED: %s (line %d)\n", #cond, __LINE__); failures++; } } while (0)

static int value = 1;   /* a global: parent and child each get their own copy */

int main(void) {
    int status = 0;

    /* with no children, wait has nothing to wait for */
    CHECK(wait(&status) == -1);

    /* fork: the child gets 0, the parent gets the child's id, and the exit code travels back */
    int pid = fork();
    if (pid == 0) {
        value = 99;   /* this changes the child's copy only */
        printf("child: my id is %d, value is %d\n", getpid(), value);
        exit(7);
    }
    CHECK(pid > 0);
    CHECK(waitpid(pid, &status, 0) == pid);
    CHECK(status == 7);
    CHECK(value == 1);   /* the parent's copy did not change */

    /* memory on the heap is copied too */
    char *msg = malloc(32);
    strcpy(msg, "heap data");
    pid = fork();
    if (pid == 0) {
        strcpy(msg, "changed");
        exit(strcmp(msg, "changed") == 0 ? 0 : 1);
    }
    CHECK(waitpid(pid, &status, 0) == pid && status == 0);
    CHECK(strcmp(msg, "heap data") == 0);
    free(msg);

    /* exec: the child becomes another program */
    pid = fork();
    if (pid == 0) {
        exec("/bin/echo", "from exec");
        exit(99);   /* only reached if exec failed */
    }
    CHECK(waitpid(pid, &status, 0) == pid && status == 0);

    /* exec of something that can't run fails, and the program carries on */
    CHECK(exec("/bin/no-such-program", "") == -1);
    CHECK(exec("/etc/motd", "") == -1);   /* a file, but not a program */

    /* spawn is fork and exec together. Start three at once and collect all three */
    for (int i = 0; i < 3; i++) CHECK(spawn("/bin/echo", "spawned") > 0);
    CHECK(spawn("/bin/no-such-program", "") == -1);
    int collected = 0;
    for (int i = 0; i < 3; i++) {
        int p = wait(&status);
        if (p > 0 && status == 0) collected++;
    }
    CHECK(collected == 3);
    CHECK(wait(&status) == -1);

    /* a child that ends before the parent waits: its exit code is kept until collected */
    pid = fork();
    if (pid == 0) exit(3);
    msleep(150);
    CHECK(waitpid(pid, &status, 0) == pid && status == 3);

    /* WNOHANG: do not wait. A child that is still running gives 0 */
    pid = fork();
    if (pid == 0) {
        msleep(200);
        exit(5);
    }
    CHECK(waitpid(pid, &status, WNOHANG) == 0);
    CHECK(waitpid(pid, &status, 0) == pid && status == 5);

    /* open files are shared: the child writes first, the parent goes on after it in the same file */
    int fd = open("/tmp/forktest.txt", O_WRONLY | O_CREAT | O_TRUNC);
    CHECK(fd >= 0);
    pid = fork();
    if (pid == 0) {
        write(fd, "child\n", 6);
        close(fd);   /* closing it here must not close it for the parent */
        exit(0);
    }
    CHECK(waitpid(pid, &status, 0) == pid && status == 0);
    CHECK(write(fd, "parent\n", 7) == 7);
    close(fd);

    FILE *f = fopen("/tmp/forktest.txt", "r");
    CHECK(f != NULL);
    if (f) {
        char line[32];
        CHECK(fgets(line, sizeof line, f) != NULL && strcmp(line, "child\n") == 0);
        CHECK(fgets(line, sizeof line, f) != NULL && strcmp(line, "parent\n") == 0);
        fclose(f);
    }
    remove("/tmp/forktest.txt");

    if (failures == 0) puts("fork self-test passed");
    else printf("fork self-test FAILED: %d checks\n", failures);
    return failures ? 1 : 0;
}
