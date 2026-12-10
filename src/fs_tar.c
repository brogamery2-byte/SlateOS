/*
 * The initial ramdisk file system: a read-only view of a tar archive that is
 * part of the kernel image.
 *
 * tar is a very simple format. The archive is a series of entries. Each one
 * is a 512-byte header (the file name, its size written in octal text, its
 * type...) followed by the file's bytes, padded to a multiple of 512. Two
 * empty blocks mark the end. There is no index, so at start we walk through the
 * archive once and remember where every entry is.
 */
#include "vfs.h"
#include "kstring.h"

#define TAR_MAX_ENTRIES 128

struct tent {
    char path[VFS_PATH_MAX];   /* without a leading slash: "etc/motd" */
    bool is_dir;
    const uint8_t *data;       /* points into the archive */
    uint32_t size;
};

static struct tent ents[TAR_MAX_ENTRIES];
static uint32_t nents = 0;

static uint32_t parse_octal(const uint8_t *s, uint32_t n) {
    uint32_t v = 0;
    uint32_t i = 0;
    while (i < n && s[i] == ' ') i++;
    for (; i < n && s[i] >= '0' && s[i] <= '7'; i++) v = v * 8 + (uint32_t)(s[i] - '0');
    return v;
}

static void add_entry(const char *raw, bool is_dir, const uint8_t *data, uint32_t size) {
    while (raw[0] == '.' && raw[1] == '/') raw += 2;
    while (raw[0] == '/') raw++;
    uint32_t len = (uint32_t)strlen(raw);
    while (len > 0 && raw[len - 1] == '/') {   /* "etc/" is a directory */
        len--;
        is_dir = true;
    }
    if (len == 0 || len >= VFS_PATH_MAX || nents >= TAR_MAX_ENTRIES) return;
    if (len == 1 && raw[0] == '.') return;

    struct tent *e = &ents[nents++];
    memcpy(e->path, raw, len);
    e->path[len] = 0;
    e->is_dir = is_dir;
    e->data = data;
    e->size = is_dir ? 0 : size;
}

bool tarfs_init(const uint8_t *image, uint32_t size) {
    nents = 0;
    uint32_t pos = 0;

    while (pos + 512 <= size) {
        const uint8_t *h = image + pos;
        if (h[0] == 0) break;                          /* an empty block: the end */
        if (memcmp(h + 257, "ustar", 5) != 0) return false;   /* not a tar header */

        uint32_t fsize = parse_octal(h + 124, 12);
        char type = (char)h[156];

        /* the name is the 'prefix' field, a slash, and the 'name' field */
        char name[256];
        uint32_t n = 0;
        for (uint32_t i = 0; i < 155 && h[345 + i] && n < 100; i++) name[n++] = (char)h[345 + i];
        if (n > 0) name[n++] = '/';
        for (uint32_t i = 0; i < 100 && h[i] && n < 250; i++) name[n++] = (char)h[i];
        name[n] = 0;

        uint32_t data_pos = pos + 512;
        if (data_pos + fsize > size) return false;     /* the archive is cut off */

        if (type == '0' || type == 0) add_entry(name, false, image + data_pos, fsize);
        else if (type == '5') add_entry(name, true, 0, 0);

        pos = data_pos + ((fsize + 511) & ~511u);
    }
    return nents > 0;
}

uint32_t tarfs_entry_count(void) {
    return nents;
}

static int tar_stat(const char *path, struct vfs_stat *st) {
    const char *p = path + 1;   /* the entries have no leading slash */
    uint32_t pl = (uint32_t)strlen(p);

    if (pl == 0) {   /* the root */
        st->size = 0;
        st->is_dir = true;
        return 0;
    }
    for (uint32_t i = 0; i < nents; i++) {
        if (strcmp(ents[i].path, p) == 0) {
            st->size = ents[i].size;
            st->is_dir = ents[i].is_dir;
            return 0;
        }
    }
    /* a directory with no entry of its own, but with files in it */
    for (uint32_t i = 0; i < nents; i++) {
        if (strncmp(ents[i].path, p, pl) == 0 && ents[i].path[pl] == '/') {
            st->size = 0;
            st->is_dir = true;
            return 0;
        }
    }
    return VFS_ENOENT;
}

static int tar_read(const char *path, uint32_t offset, void *buf, uint32_t n) {
    const char *p = path + 1;
    for (uint32_t i = 0; i < nents; i++) {
        if (ents[i].is_dir || strcmp(ents[i].path, p) != 0) continue;
        if (offset >= ents[i].size) return 0;
        uint32_t avail = ents[i].size - offset;
        if (n > avail) n = avail;
        memcpy(buf, ents[i].data + offset, n);
        return (int)n;
    }
    return VFS_ENOENT;
}

/* If entry lies inside directory dir (dl characters long, 0 for the root), give the name of the child it belongs to. */
static bool child_of(const char *entry, const char *dir, uint32_t dl, const char **name, uint32_t *len) {
    const char *p = entry;
    if (dl > 0) {
        if (strncmp(p, dir, dl) != 0 || p[dl] != '/') return false;
        p += dl + 1;
    }
    if (*p == 0) return false;
    uint32_t n = 0;
    while (p[n] && p[n] != '/') n++;
    *name = p;
    *len = n;
    return true;
}

/* There are no directory records to walk, so the children are found by looking at every path. */
static int tar_readdir(const char *path, uint32_t index, struct vfs_dirent *out) {
    struct vfs_stat st;
    int r = tar_stat(path, &st);
    if (r < 0) return r;
    if (!st.is_dir) return VFS_ENOTDIR;

    const char *dir = path + 1;
    uint32_t dl = (uint32_t)strlen(dir);
    uint32_t seen = 0;

    for (uint32_t i = 0; i < nents; i++) {
        const char *name;
        uint32_t len;
        if (!child_of(ents[i].path, dir, dl, &name, &len)) continue;

        /* the same child shows up once for every file inside it: count it only the first time */
        bool duplicate = false;
        for (uint32_t j = 0; j < i && !duplicate; j++) {
            const char *other;
            uint32_t other_len;
            if (child_of(ents[j].path, dir, dl, &other, &other_len) &&
                other_len == len && strncmp(other, name, len) == 0) duplicate = true;
        }
        if (duplicate) continue;

        if (seen++ != index) continue;

        uint32_t copy = len < VFS_NAME_MAX - 1 ? len : VFS_NAME_MAX - 1;
        memcpy(out->name, name, copy);
        out->name[copy] = 0;
        out->is_dir = name[len] == '/' || ents[i].is_dir;
        out->size = out->is_dir ? 0 : ents[i].size;
        return 1;
    }
    return 0;
}

const struct fs_ops tarfs_ops = {
    .stat = tar_stat,
    .read = tar_read,
    .readdir = tar_readdir,
    /* writing is not possible: the other operations stay NULL */
};
