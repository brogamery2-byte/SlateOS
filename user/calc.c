/*
 * A tiny interactive calculator. Type things like  12 * 3  or  100 / 7,
 * and quit when you are done. It reads the keyboard with read_line.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

int main(void) {
    puts("calc: type something like 12 * 3 (+ - * /), or quit");

    char line[64];
    for (;;) {
        printf("calc> ");
        read_line(line, sizeof line);
        if (strcmp(line, "quit") == 0 || strcmp(line, "exit") == 0) break;

        /* first number, then the operator, then the second number */
        char *p = line;
        int a = atoi(p);
        while (*p == ' ') p++;
        if (*p == '-' || *p == '+') p++;
        while (isdigit(*p)) p++;
        while (*p == ' ') p++;

        char op = *p;
        if (op == 0) {
            puts("Type two numbers with an operator between them, for example: 6 * 7");
            continue;
        }
        int b = atoi(p + 1);

        switch (op) {
        case '+':
            printf("%d\n", a + b);
            break;
        case '-':
            printf("%d\n", a - b);
            break;
        case '*':
            printf("%d\n", a * b);
            break;
        case '/':
            if (b == 0) puts("You can't divide by zero.");
            else printf("%d\n", a / b);
            break;
        default:
            printf("I don't know the operator '%c'.\n", op);
            break;
        }
    }

    puts("bye");
    return 0;
}
