#ifndef SLATEOS_VFS_H
#define SLATEOS_VFS_H

#include <stdint.h>
#include <stdbool.h>
#include "syscall.h"

/*
 * The virtual filesystem (VFS): one tree of files and directories that is made
 * of several real file systems glued together. Each file system is mounted at
 * a directory. A path is matched to the mount with the longest matching name,
 * and the rest of the path is handed to that file system.
 *
 *   /       the initial ramdisk (read-only, a tar archive in the kernel image)
 *   /tmp    a RAM disk (read-write, gone after a reboot)
 */

#define VFS_PATH_MAX 128
#define VFS_NAME_MAX SYS_NAME_MAX
#define VFS_MAX_OPEN 64

/* Errors. All are negative so they can be told apart from sizes and handles. */
#define VFS_ENOENT    (-2)   /* no such file or directory */
#define VFS_EISDIR    (-3)   /* is a directory */
#define VFS_ENOTDIR   (-4)   /* is not a directory */
#define VFS_EROFS     (-5)   /* read-only file system */
#define VFS_ENOSPC    (-6)   /* out of space or memory */
#define VFS_EEXIST    (-7)   /* already exists */
#define VFS_EINVAL    (-8)   /* invalid argument */
#define VFS_EMFILE    (-9)   /* too many open files */
#define VFS_EBADF     (-10)  /* bad file descriptor, or wrong mode */
#define VFS_ENOTEMPTY (-11)  /* directory is not empty */

struct vfs_stat {
    uint32_t size;
    bool is_dir;
};

struct vfs_dirent {
    char name[VFS_NAME_MAX];
    bool is_dir;
    uint32_t size;
};

/*
 * What a file system has to provide. Paths are relative to the mount point and
 * always start with a slash ("/" is the root of the file system). A read-only
 * file system leaves the writing operations NULL.
 */
struct fs_ops {
    int (*stat)(const char *path, struct vfs_stat *st);
    int (*read)(const char *path, uint32_t offset, void *buf, uint32_t n);          /* bytes read */
    int (*write)(const char *path, uint32_t offset, const void *buf, uint32_t n);   /* bytes written */
    int (*readdir)(const char *path, uint32_t index, struct vfs_dirent *out);       /* 1 = stored, 0 = past the end */
    int (*create)(const char *path);
    int (*mkdir)(const char *path);
    int (*unlink)(const char *path);
    int (*truncate)(const char *path);
};

/* The two file systems (fs_tar.c and fs_ram.c). */
extern const struct fs_ops tarfs_ops;
extern const struct fs_ops ramfs_ops;
bool     tarfs_init(const uint8_t *image, uint32_t size);
uint32_t tarfs_entry_count(void);
void     ramfs_init(void);

/* Set up the file systems and mount them. Returns false if the initrd is not a valid archive. */
bool     vfs_init(const uint8_t *initrd, uint32_t initrd_size);
uint32_t vfs_file_count(void);
const char *vfs_strerror(int err);

/* Whole paths. Relative paths are taken from /. */
int vfs_stat(const char *path, struct vfs_stat *st);
int vfs_readdir(const char *path, uint32_t index, struct vfs_dirent *out);
int vfs_mkdir(const char *path);
int vfs_unlink(const char *path);

/* Open files. A handle is a small number. */
int vfs_open(const char *path, uint32_t flags);
int vfs_close(int handle);
int vfs_read(int handle, void *buf, uint32_t n);
int vfs_write(int handle, const void *buf, uint32_t n);
int vfs_seek(int handle, int32_t offset, uint32_t whence);
int vfs_readdir_h(int handle, uint32_t index, struct vfs_dirent *out);

/* Read a whole file into memory from kmalloc. The caller frees it with kfree. One extra zero byte follows the data. */
int vfs_read_file(const char *path, uint8_t **data, uint32_t *size);

/* Exercises the VFS. Returns true if everything works. */
bool vfs_selftest(void);

#endif
