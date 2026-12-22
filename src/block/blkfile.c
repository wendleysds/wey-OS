#include <device/blkdev.h>
#include <kernel/sched.h>
#include <lib/string.h>
#include <lib/div64.h>
#include <def/errno.h>

struct sync_wait { volatile int done; };

static void blk_sync_endio(struct bio *bio){
	((struct sync_wait*)bio->private)->done = 1;
}

static int blk_rw_sectors(struct blkdev *bdev, sector_t sector, size_t nr_sectors, void *buf, int op){
	if (!nr_sectors) return 0;

	struct sync_wait wait = {0};
	struct bio bio = {
		.sector     = bdev->start_sector + sector,
		.nr_sectors = nr_sectors,
		.buffer     = buf,
		.op         = op,
		.bdev       = bdev,
		.private    = &wait,
		.end_io     = blk_sync_endio,
	};

	int ret = blk_submit_bio(bdev, &bio);
	if (ret < 0)
		return ret;

	while (!wait.done){
		schedule();
	}

	return bio.status;
}

static int blk_rw_sector(struct blkdev *bdev, sector_t sector, void *buf, int op){
	return blk_rw_sectors(bdev, sector, 1, buf, op);
}

static uint64_t blkdev_size(struct blkdev *bdev){
	return (uint64_t)bdev->nr_sectors * bdev->disk->sec_size;
}

static ssize_t blkdev_rw(struct file *file, uint8_t *buf, size_t count, off_t *pos, int op){
	struct blkdev *bdev = file->private_data;

	const uint32_t ssize = bdev->disk->sec_size;
	const uint64_t size = blkdev_size(bdev);

	if (*pos < 0)
		return -EINVAL;

	if (!count)
		return 0;

	if ((uint64_t)*pos >= size)
		return op == BLK_WRITE ? -ENOSPC : 0;

	if (count > size - *pos)
		count = size - *pos;

	uint8_t *tmp = kmalloc(ssize);
	if (!tmp)
		return -ENOMEM;

	size_t done = 0;
	int ret = 0;

	while (done < count) {
		sector_t sector = *pos;
		uint32_t offset = do_div(sector, ssize);

		if (offset || count - done < ssize) {
			size_t n = ssize - offset;

			if (n > count - done)
				n = count - done;

			if (op == BLK_READ || n != ssize) {
				ret = blk_rw_sector(bdev, sector, tmp, BLK_READ);
				if (ret < 0)
					break;
			}

			if (op == BLK_READ) {
				memcpy(buf + done, tmp + offset, n);
			} else {
				memcpy(tmp + offset, buf + done, n);

				ret = blk_rw_sector(bdev, sector, tmp, BLK_WRITE);
				if (ret < 0)
					break;
			}

			done += n;
			*pos += n;
			continue;
		}

		const size_t nr = (count - done) / ssize;

		ret = blk_rw_sectors(bdev, sector, nr, buf + done, op);
		if (ret < 0)
			break;

		const size_t n = nr * ssize;

		done += n;
		*pos += n;
	}

	kfree(tmp);

	return done ? (ssize_t)done : ret;
}

static ssize_t blkdev_read(struct file *f, void *buf, size_t count, off_t *pos){
	return blkdev_rw(f, buf, count, pos, BLK_READ);
}

static ssize_t blkdev_write(struct file *f, const void *buf, size_t count, off_t *pos){
	return blkdev_rw(f, (uint8_t *)buf, count, pos, BLK_WRITE);
}

static off_t blkdev_lseek(struct file *file, off_t offset, int whence){
	const uint64_t size = blkdev_size(file->private_data);
	int64_t target;

	switch (whence) {
		case SEEK_SET: target = offset; break;
		case SEEK_CUR: target = (int64_t)file->pos + offset; break;
		case SEEK_END: target = (int64_t)size + offset; break;
		default: return -EINVAL;
	}

	if (target < 0 || (uint64_t)target > size || target > 0x7FFFFFFF)
		return -EINVAL;

	file->pos = target;
	return target;
}

static int blkdev_open(struct inode *ino, struct file *file){
	struct blkdev *bdev = blk_lookup(MAJOR(ino->dev), MINOR(ino->dev));
	if (!bdev)
		return -ENXIO;

	file->private_data = bdev;
	return SUCCESS;
}

static int blkdev_release(struct inode *ino, struct file *file){
	struct blkdev *bdev = file->private_data;

	if (bdev && bdev->disk->ops->flush)
		return bdev->disk->ops->flush(bdev);

	return SUCCESS;
}

const struct file_operations def_blk_fops = {
	.open    = blkdev_open,
	.read    = blkdev_read,
	.write   = blkdev_write,
	.lseek   = blkdev_lseek,
	.release = blkdev_release,
};
