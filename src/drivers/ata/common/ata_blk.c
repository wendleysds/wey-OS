#include <def/errno.h>
#include <kernel/printk.h>
#include <lib/stdio.h>
#include <mm/kheap.h>
#include <sync/mutex.h>

#include "../internal.h"

static DEFINE_MUTEX(major_reg_lock);
static bool ide_major_registered = false;
static bool ahci_major_registered = false;

static int ata_ensure_major(unsigned int major){
	int res = SUCCESS;

	mutex_lock(&major_reg_lock);
	if (major == ATA_MAJOR_IDE && !ide_major_registered) {
		res = blkdev_register(ATA_MAJOR_IDE, "ata-ide");
		if (res == SUCCESS) {
			ide_major_registered = true;
		}
	} else if (major == ATA_MAJOR_AHCI && !ahci_major_registered) {
		res = blkdev_register(ATA_MAJOR_AHCI, "ata-ahci");
		if (res == SUCCESS) {
			ahci_major_registered = true;
		}
	}
	mutex_unlock(&major_reg_lock);

	return res;
}

static int ata_blk_open(struct blkdev *bdev, int mode){
	(void)mode;
	if (!bdev || !bdev->disk || !bdev->disk->private) {
		return -EINVAL;
	}
	return SUCCESS;
}

static int ata_blk_submit_rq(struct blkdev *bdev, struct request *req){
	if (!bdev || !bdev->disk || !req) {
		return -EINVAL;
	}

	struct ata_device *dev = (struct ata_device *)bdev->disk->private;
	if (!dev || !dev->ops || !dev->ops->submit) {
		return -ENODEV;
	}

	if (req->op != BLK_READ && req->op != BLK_WRITE) {
		return -ENOTSUP;
	}

	return dev->ops->submit(dev, req);
}

static int ata_blk_flush(struct blkdev *bdev){
	if (!bdev || !bdev->disk) {
		return -EINVAL;
	}

	struct ata_device *dev = (struct ata_device *)bdev->disk->private;
	if (!dev || !dev->ops) {
		return -ENODEV;
	}

	if (!dev->ops->flush) {
		return SUCCESS;
	}

	return dev->ops->flush(dev);
}

static const struct block_device_ops ata_blk_ops = {
	.open = ata_blk_open,
	.submit_request = ata_blk_submit_rq,
	.flush = ata_blk_flush,
};

int ata_register_disk(struct ata_device *dev, unsigned int major, const char *prefix, int index){
	if (!dev || !dev->ops || !prefix || index < 0) {
		return -EINVAL;
	}

	int res = ata_ensure_major(major);
	if (IS_ERR_VALUE(res)) {
		pr_crit("ATA: failed to register major %u (%d)\n", major, res);
		return res;
	}

	struct gendisk *disk = gendisk_alloc();
	if (!disk) {
		return -ENOMEM;
	}

	snprintf(disk->name, sizeof(disk->name), "%s%c", prefix, 'a' + index);
	disk->major = (int)major;
	disk->minors_total = ATA_MAX_PARTITIONS;
	disk->first_minor = index * ATA_MAX_PARTITIONS;
	disk->sec_size = (uint16_t)dev->info.sec_size;
	disk->capacity = dev->info.sectors;
	disk->ops = &ata_blk_ops;
	disk->private = dev;

	res = add_disk(disk);
	if (IS_ERR_VALUE(res)) {
		pr_crit("ATA: error registering disk \"%s\" (%d)\n", disk->name, res);
		kfree(disk);
		return res;
	}

	dev->disk = disk;
	return SUCCESS;
}

void ata_unregister_disk(struct ata_device *dev){
	if (!dev || !dev->disk) {
		return;
	}

	remove_disk(dev->disk);
	kfree(dev->disk);
	dev->disk = NULL;
}
