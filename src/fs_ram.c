/*
 * A RAM disk: a file system that lives in the kernel's heap. It is writable,
 * and everything in it is lost at reboot.
 *
 * Every file and directory is one node in a fixed table. A node knows its
 * parent, its name and (for files) a block of memory with the contents.
 * Finding a path means walking down from node 0, the root.
 */
#include "vfs.h"
#include "kstring.h"
#include "mem.h"
#include "cpu.h"

#define RAM_MAX_NODES 128
#define RAM_MAX_FILE  (256u * 1024u)

struct rnode {
    bool used;
    bool is_dir;
    int parent;                /* index of the directory it is in, -1 for the root */
    char name[VFS_NAME_MAX];
    uint8_t *data;             /* files: the contents */
    uint32_t size;
    uint32_t cap;              /* how much memory data has */
};

static struct rnode rn[RAM_MAX_NODES];

void ramfs_init(void) {
    memset(rn, 0, sizeof rn);
    rn[0].used = true;
    rn[0].is_dir = true;
    rn[0].parent = -1;
}

/* The node of a path like /a/b/c, or -1. */
static int lookup(const char *path) {
    int cur = 0;
    const char *p = path;

    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != '/') p++;
        uint32_t len = (uint32_t)(p - start);

        if (!rn[cur].is_dir) return -1;
        int found = -1;
        for (int i = 1; i < RAM_MAX_NODES; i++) {
            if (rn[i].used && rn[i].parent == cur && strlen(rn[i].name) == len &&
                strncmp(rn[i].name, start, len) == 0) {
                found = i;
                break;
            }
        }
        if (found < 0) return -1;
        cur = found;
    }
    return cur;
}

/* Split "/a/b/c" into the directory node of "/a/b" and the name "c". Returns the node, or -1. */
static int parent_and_leaf(const char *path, char *leaf) {
    uint32_t len = (uint32_t)strlen(path);
    uint32_t slash = len;
    while (slash > 0 && path[slash - 1] != '/') slash--;

    uint32_t leaf_len = len - slash;
    if (leaf_len == 0 || leaf_len >= VFS_NAME_MAX) return -1;
    memcpy(leaf, path + slash, leaf_len);
    leaf[leaf_len] = 0;

    char dir[VFS_PATH_MAX];
    uint32_t dir_len = slash > 1 ? slash - 1 : 1;
    memcpy(dir, path, dir_len);
    dir[dir_len] = 0;
    return lookup(dir);
}

static int new_node(int parent, const char *name, bool is_dir) {
    for (int i = 1; i < RAM_MAX_NODES; i++) {
        if (rn[i].used) continue;
        memset(&rn[i], 0, sizeof rn[i]);
        rn[i].used = true;
        rn[i].is_dir = is_dir;
        rn[i].parent = parent;
        strncpy(rn[i].name, name, VFS_NAME_MAX - 1);
        return i;
    }
    return VFS_ENOSPC;
}

static int ram_stat(const char *path, struct vfs_stat *st) {
    int n = lookup(path);
    if (n < 0) return VFS_ENOENT;
    st->is_dir = rn[n].is_dir;
    st->size = rn[n].is_dir ? 0 : rn[n].size;
    return 0;
}

static int ram_read(const char *path, uint32_t offset, void *buf, uint32_t n) {
    int i = lookup(path);
    if (i < 0) return VFS_ENOENT;
    if (rn[i].is_dir) return VFS_EISDIR;
    if (offset >= rn[i].size) return 0;
    uint32_t avail = rn[i].size - offset;
    if (n > avail) n = avail;
    memcpy(buf, rn[i].data + offset, n);
    return (int)n;
}

/* Make sure a file has room for need bytes. The contents move to a bigger block if they have to. */
static bool ensure_capacity(struct rnode *f, uint32_t need) {
    if (need <= f->cap) return true;
    uint32_t cap = f->cap ? f->cap : 256;
    while (cap < need) cap *= 2;
    if (cap > RAM_MAX_FILE) cap = RAM_MAX_FILE;

    uint8_t *bigger = kmalloc(cap);
    if (!bigger) return false;
    if (f->data) {
        memcpy(bigger, f->data, f->size);
        kfree(f->data);
    }
    f->data = bigger;
    f->cap = cap;
    return true;
}

static int ram_write(const char *path, uint32_t offset, const void *buf, uint32_t n) {
    int i = lookup(path);
    if (i < 0) return VFS_ENOENT;
    if (rn[i].is_dir) return VFS_EISDIR;
    if (n == 0) return 0;
    if (offset > RAM_MAX_FILE || n > RAM_MAX_FILE - offset) return VFS_ENOSPC;

    uint32_t flags = irq_save();   /* the heap is not safe against task switches */
    int result;
    if (!ensure_capacity(&rn[i], offset + n)) {
        result = VFS_ENOSPC;
    } else {
        if (offset > rn[i].size) memset(rn[i].data + rn[i].size, 0, offset - rn[i].size);   /* a gap reads as zeros */
        memcpy(rn[i].data + offset, buf, n);
        if (offset + n > rn[i].size) rn[i].size = offset + n;
        result = (int)n;
    }
    irq_restore(flags);
    return result;
}

static int ram_readdir(const char *path, uint32_t index, struct vfs_dirent *out) {
    int dir = lookup(path);
    if (dir < 0) return VFS_ENOENT;
    if (!rn[dir].is_dir) return VFS_ENOTDIR;

    uint32_t seen = 0;
    for (int i = 1; i < RAM_MAX_NODES; i++) {
        if (!rn[i].used || rn[i].parent != dir) continue;
        if (seen++ != index) continue;
        strncpy(out->name, rn[i].name, VFS_NAME_MAX - 1);
        out->name[VFS_NAME_MAX - 1] = 0;
        out->is_dir = rn[i].is_dir;
        out->size = rn[i].is_dir ? 0 : rn[i].size;
        return 1;
    }
    return 0;
}

static int make_node(const char *path, bool is_dir) {
    char leaf[VFS_NAME_MAX];
    int parent = parent_and_leaf(path, leaf);
    if (parent < 0 || !rn[parent].is_dir) return VFS_ENOENT;
    if (lookup(path) >= 0) return VFS_EEXIST;
    int n = new_node(parent, leaf, is_dir);
    return n < 0 ? n : 0;
}

static int ram_create(const char *path) {
    return make_node(path, false);
}

static int ram_mkdir(const char *path) {
    return make_node(path, true);
}

static int ram_unlink(const char *path) {
    int i = lookup(path);
    if (i < 0) return VFS_ENOENT;
    if (i == 0) return VFS_EINVAL;   /* the root can't be deleted */

    if (rn[i].is_dir) {
        for (int k = 1; k < RAM_MAX_NODES; k++) {
            if (rn[k].used && rn[k].parent == i) return VFS_ENOTEMPTY;
        }
    }

    uint32_t flags = irq_save();
    if (rn[i].data) kfree(rn[i].data);
    memset(&rn[i], 0, sizeof rn[i]);
    irq_restore(flags);
    return 0;
}

static int ram_truncate(const char *path) {
    int i = lookup(path);
    if (i < 0) return VFS_ENOENT;
    if (rn[i].is_dir) return VFS_EISDIR;

    uint32_t flags = irq_save();
    if (rn[i].data) kfree(rn[i].data);
    rn[i].data = 0;
    rn[i].size = 0;
    rn[i].cap = 0;
    irq_restore(flags);
    return 0;
}

const struct fs_ops ramfs_ops = {
    .stat = ram_stat,
    .read = ram_read,
    .write = ram_write,
    .readdir = ram_readdir,
    .create = ram_create,
    .mkdir = ram_mkdir,
    .unlink = ram_unlink,
    .truncate = ram_truncate,
};
