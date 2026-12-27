#include <arch-config.h>
#include <def/errno.h>
#include <kernel/sched.h>
#include <kernel/printk.h>
#include <kernel/wait_event.h>
#include <mm/kmap.h>
#include <asm/cpu.h>

#include "ide_internal.h"

static inline uint8_t ide_status(struct ide_channel *ch){
	return io_read8(&ch->io_reg, IDE_REG_STATUS);
}

static inline uint8_t ide_alt_status(struct ide_channel *ch){
	return io_read8(&ch->ctrl_reg, 0);
}

static inline void ide_delay_400ns(struct ide_channel *ch){
	for (int i = 0; i < 4; i++) {
		(void)ide_alt_status(ch);
	}
}

static int ide_wait_not_bsy(struct ide_channel *ch, uint32_t timeout_ms){
	const time_ns_t deadline = clock_get_monotonic_ns() + (time_ns_t)timeout_ms * 1000000ULL;

	while (clock_get_monotonic_ns() < deadline) {
		uint8_t st = ide_alt_status(ch);
		if (!(st & ATA_SR_BSY)) {
			return SUCCESS;
		}
		cpu_relax();
	}

	return (ide_alt_status(ch) & ATA_SR_BSY) ? -ETIME : SUCCESS;
}

static int ide_wait_drq(struct ide_channel *ch, uint32_t timeout_ms){
	const time_ns_t deadline = clock_get_monotonic_ns() + (time_ns_t)timeout_ms * 1000000ULL;

	while (clock_get_monotonic_ns() < deadline) {
		uint8_t st = ide_alt_status(ch);
		if (st == 0x00 || st == 0xFF) {
			return -ENODEV;
		}

		if (st & (ATA_SR_ERR | ATA_SR_DF)) {
			return -EIO;
		}

		if (!(st & ATA_SR_BSY) && (st & ATA_SR_DRQ)) {
			return SUCCESS;
		}

		cpu_relax();
	}

	return -ETIME;
}

static void ide_select_drive(struct ide_channel *ch, uint8_t drive, uint8_t lba_top){
	io_write8(&ch->io_reg, IDE_REG_HDDEVSEL,
		(uint8_t)(0xE0 | 
		((drive & 1) << 4) | 
		(lba_top & 0x0F))
	);

	ide_delay_400ns(ch);
}

static void ide_read_words(struct ide_channel *ch, uint16_t *dst, size_t words){
	if (ch->io_reg.type == IO_TYPE_PIO) {
		port_readsw(ch->io_reg.pio_base + IDE_REG_DATA, dst, (uint32_t)words);
		return;
	}

	for (size_t i = 0; i < words; i++) {
		dst[i] = io_read16(&ch->io_reg, IDE_REG_DATA);
	}
}

static void ide_write_words(struct ide_channel *ch, const uint16_t *src, size_t words){
	if (ch->io_reg.type == IO_TYPE_PIO) {
		port_writesw(ch->io_reg.pio_base + IDE_REG_DATA, src, (uint32_t)words);
		return;
	}

	for (size_t i = 0; i < words; i++) {
		io_write16(&ch->io_reg, IDE_REG_DATA, src[i]);
	}
}

void ide_irq_handler(struct irq_info *info){
	struct ide_channel *ch = (struct ide_channel *)info->device;
	if (!ch) {
		return;
	}

	spin_lock(&ch->irq_lock);
	if (!ch->irq_pending) {
		spin_unlock(&ch->irq_lock);
		return;
	}

	const uint8_t alt = ide_alt_status(ch);
	if (alt & ATA_SR_BSY) {
		spin_unlock(&ch->irq_lock);
		return;
	}

	(void)ide_status(ch);
	ch->irq_done = true;
	ch->irq_pending = false;
	spin_unlock(&ch->irq_lock);

	wake_up(&ch->waitq);
}

static void ide_prepare_irq(struct ide_channel *ch){
	unsigned long flags;
	spin_lock_irqsave(&ch->irq_lock, &flags);
	ch->irq_done = false;
	ch->irq_pending = true;
	spin_unlock_irqrestore(&ch->irq_lock, &flags);
}

static int ide_wait_irq(struct ide_channel *ch, uint32_t timeout_ms){
	const int64_t rem = wait_event_timeout(
		&ch->waitq,
		ch->irq_done,
		(time_ns_t)timeout_ms * 1000000ULL
	);

	unsigned long flags;
	spin_lock_irqsave(&ch->irq_lock, &flags);
	bool completed = ch->irq_done;
	ch->irq_pending = false;
	spin_unlock_irqrestore(&ch->irq_lock, &flags);

	int res = (rem > 0 || completed) ? SUCCESS : -ETIME;

	if(res < 0){
		pr_warning("IDE: IRQ timeout\n");
	}

	return res;
}

int ide_identify(struct ide_device *dev, uint16_t *id_buf){
	struct ide_channel *ch = dev->ch;

	io_write8(&ch->ctrl_reg, 0, IDE_CTRL_NIEN);

	ide_select_drive(ch, dev->drive, 0);

	io_write8(&ch->io_reg, IDE_REG_SECCOUNT0, 0);
	io_write8(&ch->io_reg, IDE_REG_LBA0, 0);
	io_write8(&ch->io_reg, IDE_REG_LBA1, 0);
	io_write8(&ch->io_reg, IDE_REG_LBA2, 0);
	io_write8(&ch->io_reg, IDE_REG_COMMAND, ATA_CMD_IDENTIFY);

	const uint8_t st = ide_alt_status(ch);
	if (st == 0x00 || st == 0xFF) {
		io_write8(&ch->ctrl_reg, 0, 0);
		return -ENODEV;
	}

	int res = ide_wait_not_bsy(ch, IDE_TIMEOUT_MS);
	if (res != SUCCESS) {
		io_write8(&ch->ctrl_reg, 0, 0);
		return res;
	}

	/* Check for ATAPI / SATA signatures (not plain PATA) */
	const uint8_t lba1 = io_read8(&ch->io_reg, IDE_REG_LBA1);
	const uint8_t lba2 = io_read8(&ch->io_reg, IDE_REG_LBA2);
	if (lba1 != 0 || lba2 != 0) {
		io_write8(&ch->ctrl_reg, 0, 0);
		return -ENODEV;
	}

	res = ide_wait_drq(ch, IDE_TIMEOUT_MS);
	if (res != SUCCESS) {
		io_write8(&ch->ctrl_reg, 0, 0);
		return res;
	}

	ide_read_words(ch, id_buf, ATA_WORDS_PER_SEC);
	(void)ide_status(ch);
	io_write8(&ch->ctrl_reg, 0, 0);
	return SUCCESS;
}

static void ide_issue_pio_cmd(
	struct ide_device *dev, bool is_write,
	sector_t lba, uint16_t count, bool lba48
){
	struct ide_channel *ch = dev->ch;
	uint8_t cmd;

	if (lba48) {
		cmd = is_write ? ATA_CMD_WRITE_PIO_EXT : ATA_CMD_READ_PIO_EXT;
		io_write8(&ch->io_reg, IDE_REG_HDDEVSEL, (uint8_t)(0x40 | ((dev->drive & 1) << 4)));
		ide_delay_400ns(ch);

		io_write8(&ch->io_reg, IDE_REG_SECCOUNT0, (uint8_t)(count >> 8));
		io_write8(&ch->io_reg, IDE_REG_LBA0, (uint8_t)(lba >> 24));
		io_write8(&ch->io_reg, IDE_REG_LBA1, (uint8_t)(lba >> 32));
		io_write8(&ch->io_reg, IDE_REG_LBA2, (uint8_t)(lba >> 40));

		io_write8(&ch->io_reg, IDE_REG_SECCOUNT0, (uint8_t)(count & 0xFF));
		io_write8(&ch->io_reg, IDE_REG_LBA0, (uint8_t)(lba & 0xFF));
		io_write8(&ch->io_reg, IDE_REG_LBA1, (uint8_t)(lba >> 8));
		io_write8(&ch->io_reg, IDE_REG_LBA2, (uint8_t)(lba >> 16));
	} else {
		cmd = is_write ? ATA_CMD_WRITE_PIO : ATA_CMD_READ_PIO;
		ide_select_drive(ch, dev->drive, (uint8_t)((lba >> 24) & 0x0F));
		io_write8(&ch->io_reg, IDE_REG_SECCOUNT0, (uint8_t)(count & 0xFF));
		io_write8(&ch->io_reg, IDE_REG_LBA0, (uint8_t)(lba & 0xFF));
		io_write8(&ch->io_reg, IDE_REG_LBA1, (uint8_t)(lba >> 8));
		io_write8(&ch->io_reg, IDE_REG_LBA2, (uint8_t)(lba >> 16));
	}

	io_write8(&ch->io_reg, IDE_REG_COMMAND, cmd);
}

static int ide_check_completion(struct ide_channel *ch){
	int res = ide_wait_not_bsy(ch, IDE_TIMEOUT_MS);
	if (res != SUCCESS) {
		return res;
	}

	const uint8_t st = ide_status(ch);
	if (st & (ATA_SR_ERR | ATA_SR_DF)) {
		return -EIO;
	}

	return SUCCESS;
}

static int ide_pio_transfer(
	struct ide_device *dev, bool is_write,
	sector_t lba, unsigned int nr_sectors, void *buf
){
	struct ide_channel *ch = dev->ch;
	const bool lba48 = dev->ata.info.lba48;
	const unsigned int max_chunk = lba48 ? 65536U : 256U;
	const size_t words_per_sec = dev->ata.info.sec_size / 2;
	uint8_t *ptr = (uint8_t *)buf;

	while (nr_sectors > 0) {
		unsigned int chunk = (nr_sectors > max_chunk) ? max_chunk : nr_sectors;
		uint16_t raw_cnt = (chunk == max_chunk) ? 0 : (uint16_t)chunk;

		int res = ide_wait_not_bsy(ch, IDE_TIMEOUT_MS);
		if (res != SUCCESS) {
			return res;
		}

		ide_prepare_irq(ch);
		ide_issue_pio_cmd(dev, is_write, lba, raw_cnt, lba48);

		for (unsigned int s = 0; s < chunk; s++) {
			if (!is_write) {
				if (ch->irq_registered) {
					res = ide_wait_irq(ch, IDE_TIMEOUT_MS);
					if (res != SUCCESS) {
						return res;
					}
				}
				res = ide_wait_drq(ch, IDE_TIMEOUT_MS);
				if (res != SUCCESS) {
					return res;
				}
				if (s + 1 < chunk && ch->irq_registered) {
					ide_prepare_irq(ch);
				}

				ide_read_words(ch, (uint16_t *)ptr, words_per_sec);
			} else {
				res = ide_wait_drq(ch, IDE_TIMEOUT_MS);
				if (res != SUCCESS) {
					return res;
				}
				if (ch->irq_registered) {
					ide_prepare_irq(ch);
				}
				ide_write_words(ch, (const uint16_t *)ptr, words_per_sec);
				if (ch->irq_registered) {
					res = ide_wait_irq(ch, IDE_TIMEOUT_MS);
					if (res != SUCCESS) {
						return res;
					}
				}
			}

			ptr += dev->ata.info.sec_size;
		}

		res = ide_check_completion(ch);
		if (res != SUCCESS) {
			return res;
		}

		lba += chunk;
		nr_sectors -= chunk;
	}

	return SUCCESS;
}

static int ide_validate_bio(const struct ata_device *ata, const struct bio *bio){
	if (!bio->vecs || bio->nr_vecs == 0 || bio->nr_sectors == 0) {
		return -EINVAL;
	}

	if (ata->info.sec_size == 0 || (ata->info.sec_size & 1)) {
		return -EINVAL;
	}

	if (bio->sector >= ata->info.sectors ||
	    bio->nr_sectors > ata->info.sectors - bio->sector) {
		return -EINVAL;
	}

	if (!ata->info.lba48 &&
	    (bio->sector + bio->nr_sectors > 0x0FFFFFFFULL)) {
		return -EINVAL;
	}

	unsigned int total_secs = 0;
	for (unsigned int i = 0; i < bio->nr_vecs; i++) {
		const struct bio_vec *bv = &bio->vecs[i];
		if (!bv->page || bv->len == 0) {
			return -EINVAL;
		}
		if (bv->offset + bv->len > PAGE_SIZE) {
			return -EINVAL;
		}
		if ((bv->len % ata->info.sec_size) != 0) {
			return -EINVAL;
		}
		total_secs += bv->len / ata->info.sec_size;
	}

	if (total_secs != bio->nr_sectors) {
		return -EINVAL;
	}

	return SUCCESS;
}

static int ide_submit(struct ata_device *ata, struct request *req){
	struct ide_device *dev = container_of(ata, struct ide_device, ata);
	struct ide_channel *ch = dev->ch;
	bool is_write;
	int res = SUCCESS;

	switch (req->op) {
		case BLK_READ:
			is_write = false;
			break;
		case BLK_WRITE:
			is_write = true;
			break;
		default:
			return -ENOTSUP;
	}

	for (struct bio *bio = req->bio_list; bio; bio = bio->next) {
		res = ide_validate_bio(ata, bio);
		if (res != SUCCESS) {
			return res;
		}
	}

	mutex_lock(&ch->io_lock);

	for (struct bio *bio = req->bio_list; bio; bio = bio->next) {
		sector_t lba = bio->sector;

		for (unsigned int i = 0; i < bio->nr_vecs; i++) {
			struct bio_vec *bv = &bio->vecs[i];
			unsigned int nr = bv->len / ata->info.sec_size;

			uint8_t *va = (uint8_t *)kmap(bv->page);
			if (!va) {
				res = -ENOMEM;
				break;
			}

			res = ide_pio_transfer(dev, is_write, lba, nr, va + bv->offset);
			kunmap(bv->page);
			if (res != SUCCESS) {
				break;
			}

			lba += nr;
		}

		if (res != SUCCESS) {
			break;
		}
	}

	mutex_unlock(&ch->io_lock);
	return res;
}

static int ide_flush(struct ata_device *ata){
	struct ide_device *dev = container_of(ata, struct ide_device, ata);
	struct ide_channel *ch = dev->ch;
	const uint8_t cmd = ata->info.lba48 ? ATA_CMD_CACHE_FLUSH_EXT : ATA_CMD_CACHE_FLUSH;
	int res;

	mutex_lock(&ch->io_lock);

	ide_select_drive(ch, dev->drive, 0);

	res = ide_wait_not_bsy(ch, IDE_TIMEOUT_MS);
	if (res != SUCCESS) {
		goto out;
	}

	ide_prepare_irq(ch);
	io_write8(&ch->io_reg, IDE_REG_COMMAND, cmd);

	if (ch->irq_registered) {
		res = ide_wait_irq(ch, IDE_TIMEOUT_MS);
		if (res != SUCCESS) {
			goto out;
		}
	}

	res = ide_check_completion(ch);

out:
	mutex_unlock(&ch->io_lock);
	return res;
}

const struct ata_transport_ops ide_transport_ops = {
	.submit = ide_submit,
	.flush  = ide_flush,
};
