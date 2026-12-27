#include <device/blkdev.h>
#include <mm/page.h>
#include <def/errno.h>
#include <def/config.h>

static int blk_rw(
	struct blkdev *bdev,
	sector_t sector,
	unsigned int nr,
	void *buf,
	int op
) {
	if (!bdev || !buf || !nr)
		return -EINVAL;

	if (sector >= bdev->nr_sectors || nr > bdev->nr_sectors - sector)
		return -ERANGE;

	struct page *page = virt_to_page((uintptr_t)buf);
	if (!page)
		return -EINVAL;

	struct bio_vec vec = {
		.page   = page,
		.offset = (uintptr_t)buf & (PAGE_SIZE - 1),
		.len    = nr * bdev->disk->sec_size,
	};

	struct bio bio = {
		.sector     = bdev->start_sector + sector,
		.nr_sectors = nr,
		.vecs       = &vec,
		.nr_vecs    = 1,
		.op         = op,
	};

	return blk_submit_bio_wait(bdev, &bio);
}

int blk_read(struct blkdev *bdev, sector_t sector, unsigned int nr, void *buf){
	return blk_rw(bdev, sector, nr, buf, BLK_READ);
}

int blk_write(struct blkdev *bdev, sector_t sector, unsigned int nr, const void *buf){
	return blk_rw(bdev, sector, nr, (void *)buf, BLK_WRITE);
}
