#ifndef LIBC_SYS_STAT_H
#define LIBC_SYS_STAT_H

struct stat {
    unsigned int st_size;   /* size in bytes */
    int st_isdir;           /* 1 for a directory */
};

int stat(const char *path, struct stat *st);   /* 0, or -1 if the path does not exist */
int mkdir(const char *path);                   /* 0, or -1 */

#endif
