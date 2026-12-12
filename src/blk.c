/*
 * The block device layer: a list of disks and partitions, with checks that
 * keep every read and write inside its device.
 */
#include "blk.h"
#include "kstring.h"
#include "mem.h"

static struct blkdev devs[BLK_MAX_DEVICES];
static uint32_t ndevs = 0;

struct blkdev *blk_register(const char *name, const char *model, uint32_t sectors,
                            blk_io_fn read, blk_io_fn write, void *priv) {
    if (ndevs >= BLK_MAX_DEVICES) return 0;
    struct blkdev *d = &devs[ndevs++];
    memset(d, 0, sizeof *d);
    strncpy(d->name, name, sizeof d->name - 1);
    strncpy(d->model, model, sizeof d->model - 1);
    d->sectors = sectors;
    d->read = read;
    d->write = write;
    d->priv = priv;
    return d;
}

uint32_t blk_count(void) {
    return ndevs;
}

struct blkdev *blk_get(uint32_t index) {
    return index < ndevs ? &devs[index] : 0;
}

struct blkdev *blk_find(const char *name) {
    for (uint32_t i = 0; i < ndevs; i++) {
        if (strcmp(devs[i].name, name) == 0) return &devs[i];
    }
    return 0;
}

int blk_read(struct blkdev *d, uint32_t lba, uint32_t count, void *buf) {
    if (!d || !d->read) return BLK_ENODEV;
    if (count == 0) return BLK_OK;
    if (lba >= d->sectors || count > d->sectors - lba) return BLK_ERANGE;   /* no way around the end */
    return d->read(d, lba, count, buf);
}

int blk_write(struct blkdev *d, uint32_t lba, uint32_t count, const void *buf) {
    if (!d || !d->write) return BLK_ENODEV;
    if (count == 0) return BLK_OK;
    if (lba >= d->sectors || count > d->sectors - lba) return BLK_ERANGE;
    return d->write(d, lba, count, (void *)buf);
}

/* ---------- partitions ---------- */

/* A partition is a window onto part of its disk: sector 0 of the partition is sector `start` of the disk. */
static int part_read(struct blkdev *d, uint32_t lba, uint32_t count, void *buf) {
    return blk_read(d->parent, d->start + lba, count, buf);
}

static int part_write(struct blkdev *d, uint32_t lba, uint32_t count, void *buf) {
    return blk_write(d->parent, d->start + lba, count, buf);
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/*
 * The classic partition table (MBR): sector 0 of the disk. At byte 446 are
 * four entries of 16 bytes: boot flag, start (CHS), type, end (CHS), first
 * sector (LBA), number of sectors. Bytes 510 and 511 must be 0x55 and 0xAA.
 */
static void scan_partitions(struct blkdev *disk) {
    uint8_t sec[BLK_SECTOR_SIZE];
    if (blk_read(disk, 0, 1, sec) != BLK_OK) return;
    if (sec[510] != 0x55 || sec[511] != 0xAA) return;   /* no partition table */

    for (uint32_t i = 0; i < 4; i++) {
        const uint8_t *e = sec + 446 + i * 16;
        uint8_t type = e[4];
        uint32_t start = rd32(e + 8);
        uint32_t count = rd32(e + 12);

        if (type == 0 || count == 0) continue;               /* unused entry */
        if (type == 0xEE) { disk->has_gpt = true; continue; }
        if (type == 0x05 || type == 0x0F || type == 0x85) { disk->has_extended = true; continue; }
        if (start >= disk->sectors || count > disk->sectors - start) continue;   /* does not fit on the disk */

        char name[8];
        uint32_t n = (uint32_t)strlen(disk->name);
        memcpy(name, disk->name, n);
        name[n] = (char)('1' + i);
        name[n + 1] = 0;

        struct blkdev *p = blk_register(name, disk->model, count, part_read, part_write, 0);
        if (!p) return;
        p->is_partition = true;
        p->part_type = type;
        p->start = start;
        p->parent = disk;
    }
}

void blk_init(void) {
    ndevs = 0;
    ata_init();

    uint32_t disks = ndevs;   /* partitions get added to the list as we go */
    for (uint32_t i = 0; i < disks; i++) scan_partitions(&devs[i]);
}

/* ---------- self-test ---------- */

/*
 * Write something to a disk and read it back, without risking anybody's data.
 * It only happens on a disk whose very last sector starts with the words
 * SLATEOS-SCRATCH. That marker says: "the last few sectors of this disk are
 * for tests". Without the marker nothing is ever written.
 * Returns 1 if the test passed, 0 if there was no marker, -1 if it failed.
 */
static int scratch_test(struct blkdev *d) {
    if (d->sectors < 16) return 0;

    uint8_t last[BLK_SECTOR_SIZE];
    uint32_t last_lba = d->sectors - 1;
    if (blk_read(d, last_lba, 1, last) != BLK_OK) return -1;
    if (memcmp(last, "SLATEOS-SCRATCH", 15) != 0) return 0;

    /* three buffers of 4 sectors: what was there, what we write, what we read back */
    uint8_t *mem = kmalloc(3 * 4 * BLK_SECTOR_SIZE);
    if (!mem) return -1;
    uint8_t *orig = mem;
    uint8_t *pat = mem + 4 * BLK_SECTOR_SIZE;
    uint8_t *back = mem + 8 * BLK_SECTOR_SIZE;
    uint32_t first = last_lba - 4;   /* the four scratch sectors just before the marker */
    bool ok = true;

    bool have_orig = blk_read(d, first, 4, orig) == BLK_OK;
    if (!have_orig) ok = false;

    for (uint32_t i = 0; i < 4 * BLK_SECTOR_SIZE; i++) pat[i] = (uint8_t)(i * 31 + 7 + (i >> 9));

    /* write four sectors at once, read them back at once */
    if (ok && blk_write(d, first, 4, pat) != BLK_OK) ok = false;
    if (ok && blk_read(d, first, 4, back) != BLK_OK) ok = false;
    if (ok && memcmp(pat, back, 4 * BLK_SECTOR_SIZE) != 0) ok = false;

    /* and one sector at a time: both ways must agree */
    for (uint32_t s = 0; ok && s < 4; s++) {
        if (blk_read(d, first + s, 1, back) != BLK_OK) ok = false;
        else if (memcmp(back, pat + s * BLK_SECTOR_SIZE, BLK_SECTOR_SIZE) != 0) ok = false;
    }

    /* put back what was there */
    if (have_orig) {
        if (blk_write(d, first, 4, orig) != BLK_OK) ok = false;
        else if (blk_read(d, first, 4, back) != BLK_OK || memcmp(back, orig, 4 * BLK_SECTOR_SIZE) != 0) ok = false;
    }

    /* the marker must still be there */
    if (blk_read(d, last_lba, 1, back) != BLK_OK || memcmp(back, "SLATEOS-SCRATCH", 15) != 0) ok = false;

    kfree(mem);
    return ok ? 1 : -1;
}

int blk_selftest(void) {
    int result = 1;
    uint8_t a[BLK_SECTOR_SIZE];
    uint8_t b[BLK_SECTOR_SIZE];

    for (uint32_t i = 0; i < ndevs; i++) {
        struct blkdev *d = &devs[i];

        /* the first sector can be read, and nothing beyond the end can */
        if (blk_read(d, 0, 1, a) != BLK_OK) return 0;
        if (blk_read(d, d->sectors, 1, a) != BLK_ERANGE) return 0;
        if (blk_read(d, d->sectors - 1, 2, a) != BLK_ERANGE) return 0;
        if (blk_read(d, 0, 0, a) != BLK_OK) return 0;   /* zero sectors: nothing to do */
        if (blk_write(d, d->sectors, 1, a) != BLK_ERANGE) return 0;

        if (d->is_partition) {
            /* the partition's sector 0 is the disk's sector `start` */
            if (blk_read(d->parent, d->start, 1, b) != BLK_OK) return 0;
            if (blk_read(d, 0, 1, a) != BLK_OK || memcmp(a, b, BLK_SECTOR_SIZE) != 0) return 0;
        } else {
            int r = scratch_test(d);
            if (r < 0) return 0;
            if (r == 1) result = 2;
        }
    }
    return result;
}
