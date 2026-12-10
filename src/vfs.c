/*
 * The virtual filesystem layer.
 *
 * It does three things:
 *   1. cleans up paths (//, . and ..)
 *   2. finds which mounted file system a path belongs to
 *   3. keeps the table of open files (each with a position)
 * Everything else is done by the file system itself, through struct fs_ops.
 */
#include "vfs.h"
#include "kstring.h"
#include "mem.h"

struct mount {
    const char *point;
    const struct fs_ops *ops;
};

static struct mount mounts[4];
static uint32_t nmounts = 0;

struct open_file {
    bool used;
    const struct fs_ops *ops;
    char path[VFS_PATH_MAX];   /* the path inside its file system */
    uint32_t flags;
    uint32_t offset;
    bool is_dir;
};

static struct open_file files[VFS_MAX_OPEN];

bool vfs_init(const uint8_t *initrd, uint32_t initrd_size) {
    if (!tarfs_init(initrd, initrd_size)) return false;
    ramfs_init();

    mounts[0].point = "/";
    mounts[0].ops = &tarfs_ops;
    mounts[1].point = "/tmp";
    mounts[1].ops = &ramfs_ops;
    nmounts = 2;
    return true;
}

uint32_t vfs_file_count(void) {
    return tarfs_entry_count();
}

const char *vfs_strerror(int err) {
    switch (err) {
    case VFS_ENOENT:    return "no such file or directory";
    case VFS_EISDIR:    return "is a directory";
    case VFS_ENOTDIR:   return "not a directory";
    case VFS_EROFS:     return "read-only file system";
    case VFS_ENOSPC:    return "out of space";
    case VFS_EEXIST:    return "already exists";
    case VFS_EINVAL:    return "invalid argument";
    case VFS_EMFILE:    return "too many open files";
    case VFS_EBADF:     return "bad file descriptor";
    case VFS_ENOTEMPTY: return "directory not empty";
    default:            return "error";
    }
}

/*
 * Turn any path into a clean absolute one: no repeated slashes, no ".", no
 * "..", no slash at the end (except for the root itself).
 *   "/etc/../etc//motd"  ->  "/etc/motd"
 */
static bool normalize(const char *in, char *out, uint32_t max) {
    uint32_t len = 0;   /* characters in out, not counting the end marker */
    out[0] = 0;
    const char *p = in;

    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != '/') p++;
        uint32_t clen = (uint32_t)(p - start);

        if (clen == 1 && start[0] == '.') continue;
        if (clen == 2 && start[0] == '.' && start[1] == '.') {
            while (len > 0 && out[len - 1] != '/') len--;   /* drop the last name... */
            if (len > 0) len--;                             /* ...and the slash before it */
            out[len] = 0;
            continue;
        }
        if (clen >= VFS_NAME_MAX) return false;
        if (len + 1 + clen + 1 > max) return false;

        out[len++] = '/';
        for (uint32_t i = 0; i < clen; i++) out[len++] = start[i];
        out[len] = 0;
    }

    if (len == 0) {
        out[0] = '/';
        out[1] = 0;
    }
    return true;
}

/* Find the file system for a path. norm receives the clean path, rel the part for the file system. */
static const struct fs_ops *resolve(const char *path, char *norm, const char **rel) {
    if (!normalize(path, norm, VFS_PATH_MAX)) return 0;

    const struct mount *best = 0;
    uint32_t best_len = 0;
    for (uint32_t i = 0; i < nmounts; i++) {
        uint32_t pl = (uint32_t)strlen(mounts[i].point);
        bool match = pl == 1 ||
                     (strncmp(norm, mounts[i].point, pl) == 0 && (norm[pl] == 0 || norm[pl] == '/'));
        if (match && pl >= best_len) {
            best = &mounts[i];
            best_len = pl;
        }
    }
    if (!best) return 0;

    *rel = best_len == 1 ? norm : norm + best_len;
    if (**rel == 0) *rel = "/";
    return best->ops;
}

int vfs_stat(const char *path, struct vfs_stat *st) {
    char norm[VFS_PATH_MAX];
    const char *rel;
    const struct fs_ops *ops = resolve(path, norm, &rel);
    if (!ops) return VFS_EINVAL;
    return ops->stat(rel, st);
}

int vfs_readdir(const char *path, uint32_t index, struct vfs_dirent *out) {
    char norm[VFS_PATH_MAX];
    const char *rel;
    const struct fs_ops *ops = resolve(path, norm, &rel);
    if (!ops) return VFS_EINVAL;
    return ops->readdir(rel, index, out);
}

int vfs_mkdir(const char *path) {
    char norm[VFS_PATH_MAX];
    const char *rel;
    const struct fs_ops *ops = resolve(path, norm, &rel);
    if (!ops) return VFS_EINVAL;
    if (!ops->mkdir) return VFS_EROFS;
    return ops->mkdir(rel);
}

int vfs_unlink(const char *path) {
    char norm[VFS_PATH_MAX];
    const char *rel;
    const struct fs_ops *ops = resolve(path, norm, &rel);
    if (!ops) return VFS_EINVAL;
    if (!ops->unlink) return VFS_EROFS;
    return ops->unlink(rel);
}

int vfs_open(const char *path, uint32_t flags) {
    char norm[VFS_PATH_MAX];
    const char *rel;
    const struct fs_ops *ops = resolve(path, norm, &rel);
    if (!ops) return VFS_EINVAL;

    bool want_write = (flags & 3) != O_RDONLY;

    struct vfs_stat st;
    int r = ops->stat(rel, &st);
    if (r == VFS_ENOENT && (flags & O_CREAT)) {
        if (!ops->create) return VFS_EROFS;
        r = ops->create(rel);
        if (r < 0) return r;
        r = ops->stat(rel, &st);
    }
    if (r < 0) return r;

    if (st.is_dir && want_write) return VFS_EISDIR;
    if (want_write && !ops->write) return VFS_EROFS;
    if ((flags & O_TRUNC) && want_write) {
        if (!ops->truncate) return VFS_EROFS;
        r = ops->truncate(rel);
        if (r < 0) return r;
        st.size = 0;
    }

    for (int i = 0; i < VFS_MAX_OPEN; i++) {
        if (files[i].used) continue;
        files[i].used = true;
        files[i].ops = ops;
        strncpy(files[i].path, rel, VFS_PATH_MAX - 1);
        files[i].path[VFS_PATH_MAX - 1] = 0;
        files[i].flags = flags;
        files[i].offset = (flags & O_APPEND) ? st.size : 0;
        files[i].is_dir = st.is_dir;
        return i;
    }
    return VFS_EMFILE;
}

static struct open_file *file_of(int handle) {
    if (handle < 0 || handle >= VFS_MAX_OPEN || !files[handle].used) return 0;
    return &files[handle];
}

int vfs_close(int handle) {
    struct open_file *f = file_of(handle);
    if (!f) return VFS_EBADF;
    f->used = false;
    return 0;
}

int vfs_read(int handle, void *buf, uint32_t n) {
    struct open_file *f = file_of(handle);
    if (!f) return VFS_EBADF;
    if (f->is_dir) return VFS_EISDIR;
    if ((f->flags & 3) == O_WRONLY) return VFS_EBADF;

    int r = f->ops->read(f->path, f->offset, buf, n);
    if (r > 0) f->offset += (uint32_t)r;
    return r;
}

int vfs_write(int handle, const void *buf, uint32_t n) {
    struct open_file *f = file_of(handle);
    if (!f) return VFS_EBADF;
    if (f->is_dir) return VFS_EISDIR;
    if ((f->flags & 3) == O_RDONLY) return VFS_EBADF;
    if (!f->ops->write) return VFS_EROFS;

    if (f->flags & O_APPEND) {   /* always at the end, whatever happened to the position */
        struct vfs_stat st;
        if (f->ops->stat(f->path, &st) == 0) f->offset = st.size;
    }
    int r = f->ops->write(f->path, f->offset, buf, n);
    if (r > 0) f->offset += (uint32_t)r;
    return r;
}

int vfs_seek(int handle, int32_t offset, uint32_t whence) {
    struct open_file *f = file_of(handle);
    if (!f) return VFS_EBADF;
    if (f->is_dir) return VFS_EISDIR;

    int32_t base;
    if (whence == SEEK_SET) {
        base = 0;
    } else if (whence == SEEK_CUR) {
        base = (int32_t)f->offset;
    } else if (whence == SEEK_END) {
        struct vfs_stat st;
        int r = f->ops->stat(f->path, &st);
        if (r < 0) return r;
        base = (int32_t)st.size;
    } else {
        return VFS_EINVAL;
    }

    int32_t pos = base + offset;
    if (pos < 0) return VFS_EINVAL;
    f->offset = (uint32_t)pos;
    return pos;
}

int vfs_readdir_h(int handle, uint32_t index, struct vfs_dirent *out) {
    struct open_file *f = file_of(handle);
    if (!f) return VFS_EBADF;
    if (!f->is_dir) return VFS_ENOTDIR;
    return f->ops->readdir(f->path, index, out);
}

int vfs_read_file(const char *path, uint8_t **data, uint32_t *size) {
    struct vfs_stat st;
    int r = vfs_stat(path, &st);
    if (r < 0) return r;
    if (st.is_dir) return VFS_EISDIR;

    uint8_t *buf = kmalloc(st.size + 1);
    if (!buf) return VFS_ENOSPC;

    int h = vfs_open(path, O_RDONLY);
    if (h < 0) {
        kfree(buf);
        return h;
    }
    uint32_t got = 0;
    while (got < st.size) {
        int n = vfs_read(h, buf + got, st.size - got);
        if (n <= 0) break;
        got += (uint32_t)n;
    }
    vfs_close(h);

    buf[got] = 0;
    *data = buf;
    *size = got;
    return 0;
}

/* ---------- self-test ---------- */

bool vfs_selftest(void) {
    uint32_t used_before, blocks, mapped;
    heap_stats(&used_before, &blocks, &mapped);

    struct vfs_stat st;
    char buf[64];

    /* files that come with the initial ramdisk */
    if (vfs_stat("/etc/motd", &st) < 0 || st.is_dir || st.size == 0) return false;
    uint32_t motd_size = st.size;
    if (vfs_stat("/etc", &st) < 0 || !st.is_dir) return false;
    if (vfs_stat("/does/not/exist", &st) != VFS_ENOENT) return false;

    /* paths are cleaned up first */
    if (vfs_stat("/etc/../etc//./motd", &st) < 0 || st.size != motd_size) return false;
    if (vfs_stat("//", &st) < 0 || !st.is_dir) return false;
    if (vfs_stat("/../..", &st) < 0 || !st.is_dir) return false;   /* .. at the top stays at the top */
    if (vfs_stat("etc/motd", &st) < 0) return false;                /* relative paths start at / */

    /* reading */
    int h = vfs_open("/etc/hostname", O_RDONLY);
    if (h < 0) return false;
    int n = vfs_read(h, buf, sizeof buf);
    vfs_close(h);
    if (n < 7 || memcmp(buf, "slateos", 7) != 0) return false;

    /* listing a directory: every name once */
    int saw_bin = 0, saw_etc = 0, saw_tmp = 0;
    struct vfs_dirent d;
    for (uint32_t i = 0; vfs_readdir("/", i, &d) == 1; i++) {
        if (strcmp(d.name, "bin") == 0 && d.is_dir) saw_bin++;
        if (strcmp(d.name, "etc") == 0 && d.is_dir) saw_etc++;
        if (strcmp(d.name, "tmp") == 0 && d.is_dir) saw_tmp++;
    }
    if (saw_bin != 1 || saw_etc != 1 || saw_tmp != 1) return false;
    if (vfs_readdir("/etc/motd", 0, &d) != VFS_ENOTDIR) return false;

    /* the initial ramdisk is read-only */
    if (vfs_open("/etc/new", O_WRONLY | O_CREAT) != VFS_EROFS) return false;
    if (vfs_open("/etc/motd", O_WRONLY) != VFS_EROFS) return false;
    if (vfs_mkdir("/etc/dir") != VFS_EROFS) return false;
    if (vfs_unlink("/etc/motd") != VFS_EROFS) return false;

    /* /tmp is a different file system, and it can be written */
    if (vfs_mkdir("/tmp/vfstest") < 0) return false;
    if (vfs_mkdir("/tmp/vfstest") != VFS_EEXIST) return false;

    h = vfs_open("/tmp/vfstest/a.txt", O_WRONLY | O_CREAT);
    if (h < 0) return false;
    if (vfs_write(h, "hello", 5) != 5 || vfs_write(h, " world", 6) != 6) return false;
    if (vfs_read(h, buf, 1) != VFS_EBADF) return false;   /* opened for writing only */
    vfs_close(h);
    if (vfs_stat("/tmp/vfstest/a.txt", &st) < 0 || st.size != 11 || st.is_dir) return false;

    h = vfs_open("/tmp/vfstest/a.txt", O_RDONLY);
    if (h < 0) return false;
    n = vfs_read(h, buf, sizeof buf);
    if (n != 11 || memcmp(buf, "hello world", 11) != 0) return false;
    if (vfs_seek(h, 6, SEEK_SET) != 6) return false;
    n = vfs_read(h, buf, sizeof buf);
    if (n != 5 || memcmp(buf, "world", 5) != 0) return false;
    if (vfs_read(h, buf, sizeof buf) != 0) return false;   /* the end of the file */
    if (vfs_write(h, "x", 1) != VFS_EBADF) return false;    /* opened for reading only */
    vfs_close(h);

    h = vfs_open("/tmp/vfstest/a.txt", O_WRONLY | O_APPEND);
    if (h < 0 || vfs_write(h, "!", 1) != 1) return false;
    vfs_close(h);
    if (vfs_stat("/tmp/vfstest/a.txt", &st) < 0 || st.size != 12) return false;

    /* a file much bigger than the first allocation, written in pieces */
    h = vfs_open("/tmp/vfstest/big", O_RDWR | O_CREAT);
    if (h < 0) return false;
    uint8_t chunk[200];
    uint8_t back[200];
    for (uint32_t i = 0; i < sizeof chunk; i++) chunk[i] = (uint8_t)i;
    for (int k = 0; k < 500; k++) {
        if (vfs_write(h, chunk, sizeof chunk) != (int)sizeof chunk) return false;
    }
    if (vfs_seek(h, 0, SEEK_END) != 100000) return false;
    if (vfs_seek(h, 0, SEEK_SET) != 0) return false;
    for (int k = 0; k < 500; k++) {
        if (vfs_read(h, back, sizeof back) != (int)sizeof back) return false;
        if (memcmp(back, chunk, sizeof chunk) != 0) return false;
    }
    vfs_close(h);

    /* the directory lists its two files */
    int entries = 0;
    for (uint32_t i = 0; vfs_readdir("/tmp/vfstest", i, &d) == 1; i++) {
        if (strcmp(d.name, "a.txt") == 0 || strcmp(d.name, "big") == 0) entries++;
    }
    if (entries != 2) return false;

    /* O_TRUNC empties a file */
    h = vfs_open("/tmp/vfstest/a.txt", O_WRONLY | O_TRUNC);
    if (h < 0) return false;
    vfs_close(h);
    if (vfs_stat("/tmp/vfstest/a.txt", &st) < 0 || st.size != 0) return false;

    /* deleting */
    if (vfs_unlink("/tmp/vfstest") != VFS_ENOTEMPTY) return false;
    if (vfs_unlink("/tmp/vfstest/a.txt") < 0) return false;
    if (vfs_unlink("/tmp/vfstest/big") < 0) return false;
    if (vfs_stat("/tmp/vfstest/a.txt", &st) != VFS_ENOENT) return false;
    if (vfs_unlink("/tmp/vfstest") < 0) return false;
    if (vfs_unlink("/tmp/vfstest") != VFS_ENOENT) return false;

    /* all the memory the files used must have been given back */
    uint32_t used_after;
    heap_stats(&used_after, &blocks, &mapped);
    return used_after == used_before;
}
