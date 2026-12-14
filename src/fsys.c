/*
 * File system calls for user programs.
 *
 * A user program refers to an open file by a small number, the file
 * descriptor. Each process has its own table (task->fds) that maps its
 * descriptors to handles of the VFS's table of open files. Descriptors 0, 1
 * and 2 are the keyboard and the console and are handled in kernel.c, so
 * files start at 3.
 *
 * After a fork, parent and child have the same handle in their tables. So
 * every handle has a count of how many descriptors point at it, and the VFS
 * only closes the file when that count drops to zero.
 */
#include "fsys.h"
#include "vfs.h"
#include "task.h"
#include "user.h"
#include "syscall.h"

static uint16_t refs[VFS_MAX_OPEN];   /* how many descriptors use each VFS handle */

/* One descriptor stops using this handle. */
static int release(int h) {
    if (h < 0 || h >= VFS_MAX_OPEN) return VFS_EBADF;
    if (refs[h] > 0) refs[h]--;
    if (refs[h] == 0) return vfs_close(h);
    return 0;
}

static int handle_of(int fd) {
    if (fd < 3 || fd >= FD_MAX) return VFS_EBADF;
    int h = task_current()->fds[fd];
    return h >= 0 ? h : VFS_EBADF;
}

static int alloc_fd(int handle) {
    int *fds = task_current()->fds;
    for (int fd = 3; fd < FD_MAX; fd++) {
        if (fds[fd] < 0) {
            fds[fd] = handle;
            return fd;
        }
    }
    return VFS_EMFILE;
}

static int do_open(uint32_t path_ptr, uint32_t flags) {
    char path[VFS_PATH_MAX];
    if (!user_copy_string(path_ptr, path, sizeof path)) return VFS_EINVAL;

    int h = vfs_open(path, flags);
    if (h < 0) return h;
    int fd = alloc_fd(h);
    if (fd < 0) {
        vfs_close(h);
        return fd;
    }
    refs[h] = 1;
    return fd;
}

static int do_close(uint32_t fd) {
    int h = handle_of((int)fd);
    if (h < 0) return h;
    task_current()->fds[fd] = -1;
    return release(h);
}

static int do_read(uint32_t fd, uint32_t buf, uint32_t len) {
    int h = handle_of((int)fd);
    if (h < 0) return h;
    if (len > 4096) len = 4096;
    if (!user_range_ok(buf, len)) return VFS_EINVAL;
    return vfs_read(h, (void *)buf, len);
}

static int do_write(uint32_t fd, uint32_t buf, uint32_t len) {
    int h = handle_of((int)fd);
    if (h < 0) return h;
    if (len > 4096) len = 4096;
    if (!user_range_ok(buf, len)) return VFS_EINVAL;
    return vfs_write(h, (const void *)buf, len);
}

static int do_lseek(uint32_t fd, int32_t offset, uint32_t whence) {
    int h = handle_of((int)fd);
    if (h < 0) return h;
    return vfs_seek(h, offset, whence);
}

static int do_stat(uint32_t path_ptr, uint32_t out_ptr) {
    char path[VFS_PATH_MAX];
    if (!user_copy_string(path_ptr, path, sizeof path)) return VFS_EINVAL;
    if (!user_range_ok(out_ptr, sizeof(struct sys_stat))) return VFS_EINVAL;

    struct vfs_stat st;
    int r = vfs_stat(path, &st);
    if (r < 0) return r;

    struct sys_stat *out = (struct sys_stat *)out_ptr;
    out->size = st.size;
    out->is_dir = st.is_dir ? 1 : 0;
    return 0;
}

static int do_readdir(uint32_t fd, uint32_t index, uint32_t out_ptr) {
    int h = handle_of((int)fd);
    if (h < 0) return h;
    if (!user_range_ok(out_ptr, sizeof(struct sys_dirent))) return VFS_EINVAL;

    struct vfs_dirent d;
    int r = vfs_readdir_h(h, index, &d);
    if (r != 1) return r;

    struct sys_dirent *out = (struct sys_dirent *)out_ptr;
    out->size = d.size;
    out->is_dir = d.is_dir ? 1 : 0;
    for (uint32_t i = 0; i < SYS_NAME_MAX; i++) out->name[i] = d.name[i];
    return 1;
}

static int do_mkdir(uint32_t path_ptr) {
    char path[VFS_PATH_MAX];
    if (!user_copy_string(path_ptr, path, sizeof path)) return VFS_EINVAL;
    return vfs_mkdir(path);
}

static int do_unlink(uint32_t path_ptr) {
    char path[VFS_PATH_MAX];
    if (!user_copy_string(path_ptr, path, sizeof path)) return VFS_EINVAL;
    return vfs_unlink(path);
}

int fsys_call(uint32_t num, uint32_t a, uint32_t b, uint32_t c) {
    switch (num) {
    case SYS_OPEN:    return do_open(a, b);
    case SYS_CLOSE:   return do_close(a);
    case SYS_READ:    return do_read(a, b, c);
    case SYS_WRITE:   return do_write(a, b, c);
    case SYS_LSEEK:   return do_lseek(a, (int32_t)b, c);
    case SYS_STAT:    return do_stat(a, b);
    case SYS_READDIR: return do_readdir(a, b, c);
    case SYS_MKDIR:   return do_mkdir(a);
    case SYS_UNLINK:  return do_unlink(a);
    default:          return VFS_EINVAL;
    }
}

void fsys_close_all(int *fds) {
    for (int fd = 3; fd < FD_MAX; fd++) {
        if (fds[fd] >= 0) {
            release(fds[fd]);
            fds[fd] = -1;
        }
    }
}

void fsys_dup_fds(int *dst, const int *src) {
    for (int fd = 3; fd < FD_MAX; fd++) {
        dst[fd] = src[fd];
        if (src[fd] >= 0 && src[fd] < VFS_MAX_OPEN) refs[src[fd]]++;
    }
}
