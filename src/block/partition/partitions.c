#include <device/blkdev.h>
#include <kernel/printk.h>
#include <kernel/sched.h>
#include <kernel/wait.h>
#include <lib/string.h>
#include <lib/stdio.h>
#include <def/errno.h>
#include <mm/kheap.h>

#include <uapi/sys/stat.h>

#include "internal.h"

struct sync_wait {
	volatile int done;
};

static void scan_endio(struct bio *bio){
	struct sync_wait *wait = bio->private;
	wait->done = 1;
}

int __block_read(struct blkdev* dev, sector_t sector, size_t nr_sectors, void* buffer){
	if (!nr_sectors || !buffer)
		return -EINVAL;

	if (sector >= dev->nr_sectors)
		return -ERANGE;

	if (nr_sectors > dev->nr_sectors - sector)
		return -EINVAL;

	struct bio* bio = kzalloc(sizeof(struct bio));
	if(!bio) return -ENOMEM;
	memset(bio, 0x0, sizeof(struct bio));

	struct sync_wait wait = {0};

	bio->sector = sector + dev->start_sector;
	bio->nr_sectors = nr_sectors;
	bio->buffer = buffer;
	bio->op = BLK_READ;
	bio->end_io = scan_endio;
	bio->private = &wait;
	bio->next = NULL;

	int res = blk_submit_bio(dev, bio);
	if (res < 0) {
		goto out;
	}

	while (!wait.done)
		asm volatile ("hlt");

	res = bio->status;

out:
	kfree(bio);
	return res;
}

int __blk_add_disk_partition(struct gendisk *disk, uint32_t index, uint64_t start_lba, uint64_t nr_sectors) {
	if (!nr_sectors)
		return -EINVAL;

	if (start_lba >= disk->bdev->nr_sectors)
		return -EINVAL;

	if (nr_sectors > disk->bdev->nr_sectors - start_lba)
		return -EINVAL;

	struct blkdev *bdev_part = kzalloc(sizeof(struct blkdev));
	if (!bdev_part) {
		return -ENOMEM;
	}

	bdev_part->major = disk->major;
	bdev_part->minor = disk->first_minor + index;
	bdev_part->start_sector = start_lba;
	bdev_part->nr_sectors = nr_sectors;
	bdev_part->queue = disk->bdev->queue;
	bdev_part->disk = disk;

	char *name = kmalloc(32);
	if (!name){
		pr_err("BLK: failed to allocate memory for partition name");
		kfree(bdev_part);
		return -ENOMEM;
	}

	snprintf(name, 32, "%s%u", disk->name, index);

	struct device *dev = &bdev_part->dev;
	device_initialize(dev);

	dev->name = name;
	dev->devt = MKDEV(disk->major, bdev_part->minor);
	dev->mode = S_IFBLK | 0660;
	dev->driver_data = bdev_part;

	int res = device_register(dev);
	if(res < 0){
		pr_err("BLK: failed to register partition %s", name);
		kfree(name);
		kfree(bdev_part);
		return res;
	}

	list_add_tail(&bdev_part->list, &disk->blkdevs);

	pr_info("BLK: found partition \"%s\" (major=%u minor=%u start=%llu sectors=%llu)\n",
		name, bdev_part->major, bdev_part->minor,
		(unsigned long long)start_lba, (unsigned long long)nr_sectors);

	return 0;
}

static partition_entry_t partition_detect(uint8_t *buffer, size_t sector_size) {
	const uint16_t mbr_sig = *(uint16_t *)(buffer + MBR_SIGNATURE_OFFSET);
	if (mbr_sig != MBR_SIGNATURE_VALUE) {
		return PARTITION_NONE;
	}

	bool has_ee = false;
	int other_partitions = 0;

	for (int i = 0; i < MBR_PARTITION_COUNT; i++) {
		const struct mbr_partition *entry = (struct mbr_partition *)MBR_PARTITION_ENTRY(buffer, i);
		if (entry->type == MBR_TYPE_GPT_PROTECT) {
			has_ee = true;
		} else if (entry->type != MBR_TYPE_EMPTY) {
			other_partitions++;
		}
	}

	const struct gpt_header *gpt = (struct gpt_header *)(buffer + sector_size);
	const bool has_gpt_sig = (memcmp(&gpt->signature, GPT_HEADER_SIGNATURE, GPT_HEADER_SIGNATURE_SZ) == 0);

	if (has_gpt_sig) {
		if (has_ee && other_partitions == 0) {
			return PARTITION_GPT;
		}
		pr_warning("BLK: hybrid or malformed protective MBR with GPT signature\n");
		return PARTITION_NONE;
	}

	return PARTITION_MBR;
}

int blk_scan_partitions(struct gendisk *disk) {
	const uint16_t sector_size = disk->sec_size;
	if (sector_size < 512) {
		return -EINVAL;
	}

	uint8_t *buffer = kzalloc(sector_size * 2);
	if (!buffer) {
		return -ENOMEM;
	}

	int res = __block_read(disk->bdev, 0, 2, buffer);
	if (res < 0) {
		goto out;
	}

	partition_entry_t partition_type = partition_detect(buffer, sector_size);
	if (partition_type == PARTITION_GPT) {
		res = __parse_gpt_partitions(disk, buffer + sector_size);
	} else if (partition_type == PARTITION_MBR) {
		res = __parse_mbr_partitions(disk, buffer);
	} else {
		pr_warning("BLK: %s: unknown or empty partition table\n", disk->name);
		res = 0;
	}

out:
	kfree(buffer);
	return res;
}
