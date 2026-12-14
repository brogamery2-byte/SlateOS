/* Starting and waiting for processes: thin wrappers over the system calls, plus spawn. */
#include <unistd.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "usys.h"

int fork(void) {
    int r = sys_fork();
    return r < 0 ? -1 : r;
}

int exec(const char *path, const char *args) {
    sys_exec(path, args);
    return -1;   /* if we get here at all, it failed: on success the program is gone */
}

int waitpid(int pid, int *status, int options) {
    int r = sys_waitpid(pid, status, options);
    return r < 0 ? -1 : r;
}

int wait(int *status) {
    return waitpid(-1, status, 0);
}

int spawn(const char *path, const char *args) {
    struct stat st;
    if (stat(path, &st) < 0 || st.st_isdir) return -1;   /* no such program: don't even fork */

    int pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        exec(path, args);   /* the child becomes the new program */
        exit(127);          /* only reached if exec failed */
    }
    return pid;
}
