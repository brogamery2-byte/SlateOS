#ifndef LIBC_DIRENT_H
#define LIBC_DIRENT_H

struct dirent {
    char d_name[48];
    int d_isdir;
    unsigned int d_size;
};

typedef struct {
    int fd;
    int index;
    struct dirent entry;
} DIR;

DIR *opendir(const char *path);
struct dirent *readdir(DIR *d);   /* the next entry, or NULL at the end */
int closedir(DIR *d);

#endif
