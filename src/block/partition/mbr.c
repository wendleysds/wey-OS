#include <kernel/printk.h>
#include <device/blkdev.h>
#include <lib/string.h>
#include <def/errno.h>

#include "internal.h"

int __parse_mbr_partitions(struct gendisk *disk, uint8_t *sec0) {
    if (!disk || !sec0) {
        return -EINVAL;
    }

    const uint16_t mbr_sig = *(uint16_t *)(sec0 + MBR_SIGNATURE_OFFSET);
	if (mbr_sig != MBR_SIGNATURE_VALUE) {
		pr_warning("BLK: %s: invalid MBR signature\n", disk->name);
        return -EINVAL;
	}

    sector_t disk_sectors = disk->capacity;

    for (int i = 0; i < MBR_PARTITION_COUNT; i++) {
        const struct mbr_partition *part =
            (const struct mbr_partition *)MBR_PARTITION_ENTRY(sec0, i);

        uint64_t start;
        uint64_t sectors;

        if (part->type == MBR_TYPE_EMPTY) {
            continue;
        }

        if (part->type == MBR_TYPE_EXTENDED) {
            pr_warning(
                "BLK: %s: extended partition at index %d not supported\n",
                disk->name, i + 1
            );
            continue;
        }

        start = part->lbaStart;
        sectors = part->totalSectors;

        if (sectors == 0) {
            pr_warning(
                "BLK: %s: partition %d has zero sectors\n",
                disk->name, i + 1
            );
            continue;
        }

        if (start >= disk_sectors || sectors > disk_sectors - start) {
            pr_warning(
                "BLK: %s: partition %d exceeds disk boundaries\n",
                disk->name, i + 1
            );
            continue;
        }

        int res = __blk_add_disk_partition(disk, i + 1, start, sectors);

        if (res < 0) {
            pr_err(
                "BLK: %s: failed to register MBR partition %d (%d)\n",
                disk->name, i + 1, res
            );
            return res;
        }
    }

    return 0;
}
