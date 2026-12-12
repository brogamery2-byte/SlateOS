/*
 * The ATA (IDE) disk driver.
 *
 * The PC has two IDE channels, each with room for two drives (a master and a
 * slave), so up to four disks. Each channel is a block of I/O ports:
 *
 *   primary channel    ports 0x1F0 to 0x1F7, control port 0x3F6
 *   secondary channel  ports 0x170 to 0x177, control port 0x376
 *
 * The ports (counted from the first one):
 *   +0  data (16 bits)         +4  LBA bits 8-15
 *   +1  error                  +5  LBA bits 16-23
 *   +2  sector count           +6  drive select and LBA bits 24-27
 *   +3  LBA bits 0-7           +7  status (read) and command (write)
 *
 * To read a sector: say which drive and which sector, send the READ command,
 * wait until the drive says it has data (the DRQ bit), then read 256 words
 * from the data port. Writing is the same the other way round.
 *
 * This is called PIO (programmed I/O): the CPU moves every word itself. It is
 * slow, but it needs no interrupts and no memory tricks, and every emulator
 * and every PC supports it. We poll the status port instead of waiting for
 * interrupts.
 */
#include "blk.h"
#include "kstring.h"
#include "cpu.h"

#define ATA_BSY  0x80   /* status: the drive is busy */
#define ATA_DRQ  0x08   /* status: the drive wants or has data */
#define ATA_DF   0x20   /* status: drive fault */
#define ATA_ERR  0x01   /* status: error */

#define SPIN 1000000u   /* how long to wait for a drive before giving up */

struct ata_drive {
    uint16_t io;        /* first port of the channel */
    uint16_t ctl;       /* control port of the channel */
    uint8_t slave;      /* 0 = master, 1 = slave */
};

static struct ata_drive drives[4] = {
    { 0x1F0, 0x3F6, 0 },   /* hda: primary master */
    { 0x1F0, 0x3F6, 1 },   /* hdb: primary slave */
    { 0x170, 0x376, 0 },   /* hdc: secondary master */
    { 0x170, 0x376, 1 },   /* hdd: secondary slave */
};

static inline void outb(uint16_t port, uint8_t v) {
    __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

/* Read count 16-bit words from a port into memory, and the other way round. */
static inline void insw(uint16_t port, void *addr, uint32_t count) {
    __asm__ volatile("rep insw" : "+D"(addr), "+c"(count) : "d"(port) : "memory");
}

static inline void outsw(uint16_t port, const void *addr, uint32_t count) {
    __asm__ volatile("rep outsw" : "+S"(addr), "+c"(count) : "d"(port) : "memory");
}

/* After selecting a drive or sending a command, the drive needs about 400 ns before its status is valid. Reading the status four times takes that long. */
static void delay400(uint16_t ctl) {
    inb(ctl);
    inb(ctl);
    inb(ctl);
    inb(ctl);
}

/* Ask a drive who it is. Returns false if there is no ATA disk. */
static bool identify(const struct ata_drive *d, uint16_t *id) {
    uint16_t io = d->io;

    outb(io + 6, (uint8_t)(0xA0 | (d->slave << 4)));   /* select the drive */
    delay400(d->ctl);
    outb(io + 2, 0);
    outb(io + 3, 0);
    outb(io + 4, 0);
    outb(io + 5, 0);
    outb(io + 7, 0xEC);                                /* IDENTIFY */
    delay400(d->ctl);

    uint8_t s = inb(io + 7);
    if (s == 0 || s == 0xFF) return false;             /* nothing there (0xFF: the bus floats) */

    uint32_t i;
    for (i = 0; i < SPIN; i++) {
        s = inb(io + 7);
        if (!(s & ATA_BSY)) break;
    }
    if (s & ATA_BSY) return false;

    /* CD-ROM drives (ATAPI) and SATA drives in compatibility mode answer with a signature in these two ports */
    if (inb(io + 4) != 0 || inb(io + 5) != 0) return false;

    for (i = 0; i < SPIN; i++) {
        s = inb(io + 7);
        if (s & (ATA_ERR | ATA_DF)) return false;
        if (s & ATA_DRQ) break;
    }
    if (!(s & ATA_DRQ)) return false;

    insw(io, id, 256);
    return true;
}

/* Move one sector between memory and the drive. */
static int transfer_sector(const struct ata_drive *d, uint32_t lba, void *buf, bool write) {
    uint16_t io = d->io;
    uint8_t s = 0;
    uint32_t i;

    for (i = 0; i < SPIN; i++) {                       /* wait until the drive is free */
        s = inb(io + 7);
        if (!(s & ATA_BSY)) break;
    }
    if (s & ATA_BSY) return BLK_EIO;

    /* LBA28: the sector number is split over four ports. 0xE0 means "LBA mode". */
    outb(io + 6, (uint8_t)(0xE0 | (d->slave << 4) | ((lba >> 24) & 0x0F)));
    delay400(d->ctl);
    outb(io + 2, 1);
    outb(io + 3, (uint8_t)(lba & 0xFF));
    outb(io + 4, (uint8_t)((lba >> 8) & 0xFF));
    outb(io + 5, (uint8_t)((lba >> 16) & 0xFF));
    outb(io + 7, write ? 0x30 : 0x20);                 /* WRITE SECTORS or READ SECTORS */
    delay400(d->ctl);

    for (i = 0; i < SPIN; i++) {                       /* wait for the drive to be ready for the data */
        s = inb(io + 7);
        if (s & (ATA_ERR | ATA_DF)) return BLK_EIO;
        if (!(s & ATA_BSY) && (s & ATA_DRQ)) break;
    }
    if ((s & ATA_BSY) || !(s & ATA_DRQ)) return BLK_EIO;

    if (!write) {
        insw(io, buf, 256);
        return BLK_OK;
    }

    outsw(io, buf, 256);
    for (i = 0; i < SPIN; i++) {                       /* the drive is busy storing the data */
        s = inb(io + 7);
        if (!(s & ATA_BSY)) break;
    }
    if ((s & ATA_BSY) || (s & (ATA_ERR | ATA_DF))) return BLK_EIO;

    outb(io + 7, 0xE7);                                /* FLUSH CACHE: make it really reach the disk */
    delay400(d->ctl);
    for (i = 0; i < SPIN; i++) {
        s = inb(io + 7);
        if (!(s & ATA_BSY)) break;
    }
    if ((s & ATA_BSY) || (s & (ATA_ERR | ATA_DF))) return BLK_EIO;
    return BLK_OK;
}

static int ata_transfer(struct blkdev *dev, uint32_t lba, uint32_t count, void *buf, bool write) {
    const struct ata_drive *d = dev->priv;
    uint8_t *p = buf;
    for (uint32_t n = 0; n < count; n++) {
        uint32_t flags = irq_save();   /* two tasks must not talk to the drive at the same time */
        int r = transfer_sector(d, lba + n, p + (uint32_t)n * BLK_SECTOR_SIZE, write);
        irq_restore(flags);
        if (r != BLK_OK) return r;
    }
    return BLK_OK;
}

static int ata_read(struct blkdev *dev, uint32_t lba, uint32_t count, void *buf) {
    return ata_transfer(dev, lba, count, buf, false);
}

static int ata_write(struct blkdev *dev, uint32_t lba, uint32_t count, void *buf) {
    return ata_transfer(dev, lba, count, buf, true);
}

void ata_init(void) {
    /* bit 1 of the control port turns the drive's interrupts off. We poll instead. */
    outb(0x3F6, 0x02);
    outb(0x376, 0x02);

    static const char *const names[4] = { "hda", "hdb", "hdc", "hdd" };

    for (uint32_t i = 0; i < 4; i++) {
        uint16_t id[256];
        if (!identify(&drives[i], id)) continue;
        if (!(id[49] & (1u << 9))) continue;   /* a drive without LBA is too old for us */

        uint32_t sectors = (uint32_t)id[60] | ((uint32_t)id[61] << 16);
        if (sectors == 0) continue;
        if (sectors > 0x0FFFFFFFu) sectors = 0x0FFFFFFFu;   /* LBA28 can only reach the first 128 GiB */

        /* the model name is 40 characters in words 27 to 46, two characters per word, the first one in the high byte */
        char model[41];
        for (uint32_t w = 0; w < 20; w++) {
            model[w * 2] = (char)(id[27 + w] >> 8);
            model[w * 2 + 1] = (char)(id[27 + w] & 0xFF);
        }
        model[40] = 0;
        for (int k = 39; k >= 0 && model[k] == ' '; k--) model[k] = 0;   /* cut the trailing spaces */

        blk_register(names[i], model, sectors, ata_read, ata_write, &drives[i]);
    }
}
