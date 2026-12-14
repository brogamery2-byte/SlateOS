/*
 * A shell that is an ordinary program. It reads a line, starts the program
 * named on it (with spawn, which is fork and exec) and waits for it with
 * waitpid. End a line with & to leave the program running in the background.
 *
 * You can start it from the kernel's shell by typing: sh
 * Leave it with: exit
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(void) {
    puts("sh: a shell that is a program. Type a program name, help or exit.");

    char line[128];
    for (;;) {
        /* tell about background programs that have ended meanwhile */
        int status;
        int done;
        while ((done = waitpid(-1, &status, WNOHANG)) > 0) printf("[process %d finished with code %d]\n", done, status);

        printf("sh> ");
        int n = read_line(line, sizeof line);
        if (n == 0) continue;
        if (strcmp(line, "exit") == 0) break;
        if (strcmp(line, "help") == 0) {
            puts("Type the name of a program in /bin, with arguments, for example:  ls /bin   or  echo hello");
            puts("End a line with & to run it in the background.  exit leaves this shell.");
            continue;
        }

        /* the first word is the program, the rest are its arguments */
        char *args = line;
        while (*args && *args != ' ') args++;
        if (*args) {
            *args++ = 0;
            while (*args == ' ') args++;
        }

        int background = 0;
        int len = (int)strlen(args);
        while (len > 0 && args[len - 1] == ' ') args[--len] = 0;
        if (len > 0 && args[len - 1] == '&') {
            background = 1;
            args[--len] = 0;
            while (len > 0 && args[len - 1] == ' ') args[--len] = 0;
        }

        char path[96];
        if (line[0] == '/') snprintf(path, sizeof path, "%s", line);
        else snprintf(path, sizeof path, "/bin/%s", line);

        int pid = spawn(path, args);
        if (pid < 0) {
            printf("sh: %s: no such program\n", line);
            continue;
        }
        if (background) {
            printf("[started %s as process %d]\n", line, pid);
            continue;
        }
        waitpid(pid, &status, 0);
        if (status != 0) printf("[exit code %d]\n", status);
    }

    puts("sh: bye");
    return 0;
}
