#ifndef SLATEOS_BLK_H
#define SLATEOS_BLK_H

#include <stdint.h>
#include <stdbool.h>

/*
 * Block devices: disks and partitions. A block device is a long row of
 * sectors of 512 bytes that can be read and written one at a time. Everything
 * above (file systems) talks to this layer and does not care what kind of disk
 * is underneath.
 */

#define BLK_SECTOR_SIZE 512
#define BLK_MAX_DEVICES 16

#define BLK_OK      0
#define BLK_EIO    (-1)   /* the drive reported an error or did not answer */
#define BLK_ERANGE (-2)   /* the sectors asked for are outside the device */
#define BLK_ENODEV (-3)   /* no such device */

struct blkdev;
typedef int (*blk_io_fn)(struct blkdev *dev, uint32_t lba, uint32_t count, void *buf);

struct blkdev {
    char name[8];          /* "hda" for a disk, "hda1" for its first partition */
    char model[41];        /* what the drive says it is */
    uint32_t sectors;      /* size in sectors */
    uint32_t start;        /* partitions: the first sector on the parent disk */
    bool is_partition;
    uint8_t part_type;     /* partitions: the type byte from the partition table */
    bool has_gpt;          /* disks: has a GPT partition table, which is not supported yet */
    bool has_extended;     /* disks: has an extended partition, which is not supported yet */
    struct blkdev *parent; /* partitions: the disk they are on */
    blk_io_fn read;
    blk_io_fn write;
    void *priv;            /* the driver's own data */
};

/* Called by a driver for every disk it finds. */
struct blkdev *blk_register(const char *name, const char *model, uint32_t sectors,
                            blk_io_fn read, blk_io_fn write, void *priv);

/* The ATA (IDE) driver, in ata.c. */
void ata_init(void);

/* Find all disks, then the partitions on them. */
void blk_init(void);

uint32_t blk_count(void);
struct blkdev *blk_get(uint32_t index);
struct blkdev *blk_find(const char *name);

/* Read or write count sectors starting at sector lba. buf must hold count * 512 bytes. */
int blk_read(struct blkdev *dev, uint32_t lba, uint32_t count, void *buf);
int blk_write(struct blkdev *dev, uint32_t lba, uint32_t count, const void *buf);

/*
 * Test the disks. Returns 0 if something is wrong, 1 if everything read fine,
 * 2 if the write test ran too. Writes happen only on a disk that carries the
 * scratch marker (see docs/STORAGE.md), and only on its last few sectors.
 */
int blk_selftest(void);

#endif
