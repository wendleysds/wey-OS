#include <def/errno.h>
#include <kernel/clock.h>
#include <kernel/printk.h>
#include <kernel/wait_event.h>
#include <lib/string.h>
#include <mm/kheap.h>

#include <asm/cpu.h>
#include "ahci_internal.h"

static int ahci_wait_reg_clear(
	const io_region_t *regs,
	uintptr_t off,
	uint32_t mask,
	uint32_t timeout_ms
){
	const time_ns_t deadline =
		clock_get_monotonic_ns()
		+ (time_ns_t)timeout_ms * 1000000ULL;

	while (clock_get_monotonic_ns() < deadline) {
		if ((io_read32(regs, off) & mask) == 0) {
			return SUCCESS;
		}

		cpu_relax();
	}

	return ((io_read32(regs, off) & mask) == 0) ? SUCCESS : -ETIME;
}

static int ahci_stop_cmd(struct ahci_port *port) {
	uint32_t cmd = io_read32(&port->regs, PX_CMD);
	cmd &= ~PX_CMD_ST;
	io_write32(&port->regs, PX_CMD, cmd);

	int res = ahci_wait_reg_clear(&port->regs, PX_CMD, PX_CMD_CR, 500);
	if (res != SUCCESS) {
		return res;
	}

	cmd = io_read32(&port->regs, PX_CMD);
	cmd &= ~PX_CMD_FRE;
	io_write32(&port->regs, PX_CMD, cmd);

	return ahci_wait_reg_clear(&port->regs, PX_CMD, PX_CMD_FR, 500);
}

static int ahci_start_cmd(struct ahci_port *port) {
	int res = ahci_wait_reg_clear(&port->regs, PX_CMD, PX_CMD_CR, 500);
	if (res != SUCCESS) {
		return res;
	}

	uint32_t cmd = io_read32(&port->regs, PX_CMD);
	cmd |= PX_CMD_FRE | PX_CMD_ST;
	io_write32(&port->regs, PX_CMD, cmd);
	return SUCCESS;
}

// TODO: Change page_to_virt to kmap to handle HIGHMEM without segfaults
static int ahci_port_init_dma(struct ahci_port *port) {
	port->dma_page = page_alloc(0, PG_KERNEL);
	if (!port->dma_page) {
		return -ENOMEM;
	}

	/* Order 2 = 4 pages = 16 KiB = 32 * 512 B Command Tables */
	port->cmd_tbl_pages = page_alloc(2, PG_KERNEL);
	if (!port->cmd_tbl_pages) {
		page_free(port->dma_page);
		port->dma_page = NULL;
		return -ENOMEM;
	}

	const vaddr_t dma_virt = (vaddr_t)page_to_virt(port->dma_page);
	const paddr_t dma_phys = (paddr_t)page_to_phys(port->dma_page);
	memset((void *)dma_virt, 0, PAGE_SIZE);

	/* Layout inside dma_page: CLB [0x000..0x3FF], RX FIS [0x400..0x4FF], ID [0x500..0x6FF] */
	port->cmd_list        = (struct ahci_cmd_header *)dma_virt;
	port->rx_fis          = (void *)(dma_virt + 0x400);
	port->id_scratch      = (uint16_t *)(dma_virt + 0x500);
	port->id_scratch_phys = dma_phys + 0x500;

	const vaddr_t tbl_virt = (vaddr_t)page_to_virt(port->cmd_tbl_pages);
	const paddr_t tbl_phys = (paddr_t)page_to_phys(port->cmd_tbl_pages);
	memset((void *)tbl_virt, 0, PAGE_SIZE * 4);

	port->cmd_tables      = (struct ahci_cmd_table *)tbl_virt;
	port->cmd_tables_phys = tbl_phys;

	for (uint32_t i = 0; i < AHCI_MAX_SLOTS; i++) {
		const paddr_t ct_phys = tbl_phys + (paddr_t)(i * sizeof(struct ahci_cmd_table));
		port->cmd_list[i].ctba  = (uint32_t)(ct_phys & 0xFFFFFFFFULL);
		port->cmd_list[i].ctbau = (uint32_t)((uint64_t)ct_phys >> 32);
	}

	io_write32(&port->regs, PX_CLB,  (uint32_t)(dma_phys & 0xFFFFFFFFULL));
	io_write32(&port->regs, PX_CLBU, (uint32_t)((uint64_t)dma_phys >> 32));

	const paddr_t fb_phys = dma_phys + 0x400;
	io_write32(&port->regs, PX_FB,  (uint32_t)(fb_phys & 0xFFFFFFFFULL));
	io_write32(&port->regs, PX_FBU, (uint32_t)((uint64_t)fb_phys >> 32));

	io_write32(&port->regs, PX_IS,   0xFFFFFFFFU);
	io_write32(&port->regs, PX_SERR, 0xFFFFFFFFU);
	io_write32(&port->regs, PX_IE,   PX_IE_DEFAULT);

	return SUCCESS;
}

static void ahci_port_free_dma(struct ahci_port *port) {
	if (port->cmd_tbl_pages) {
		page_free(port->cmd_tbl_pages);
		port->cmd_tbl_pages = NULL;
	}

	if (port->dma_page) {
		page_free(port->dma_page);
		port->dma_page = NULL;
	}
}

static int ahci_find_free_slot_locked(struct ahci_port *port) {
	const uint8_t limit = port->hba->nr_slots;
	for (uint8_t i = 0; i < limit; i++) {
		if (!(port->slot_bitmap & (1U << i))) {
			return (int)i;
		}
	}
	return -1;
}

static int ahci_alloc_slot(struct ahci_port *port) {
	unsigned long flags;
	int slot = -1;

	for (;;) {
		spin_lock_irqsave(&port->lock, &flags);
		slot = ahci_find_free_slot_locked(port);
		if (slot >= 0) {
			port->slot_bitmap |= (1U << slot);
			port->slots[slot].done = false;
			port->slots[slot].error = 0;
			spin_unlock_irqrestore(&port->lock, &flags);
			return slot;
		}
		spin_unlock_irqrestore(&port->lock, &flags);

		const int64_t rem = wait_event_timeout(
			&port->slot_waitq,
			port->slot_bitmap != ((port->hba->nr_slots == 32)
				? 0xFFFFFFFFU
				: ((1U << port->hba->nr_slots) - 1U)
			),
			(time_ns_t)AHCI_TIMEOUT_MS * 1000000ULL);

		if (rem == 0) {
			return -ETIME;
		}
	}
}

static void ahci_free_slot(struct ahci_port *port, int slot) {
	unsigned long flags;
	spin_lock_irqsave(&port->lock, &flags);
	port->slot_bitmap &= ~(1U << slot);
	port->active_mask &= ~(1U << slot);
	spin_unlock_irqrestore(&port->lock, &flags);

	wake_up(&port->slot_waitq);
}

static int ahci_issue_slot(struct ahci_port *port, int slot, uint32_t timeout_ms) {
	int res = ahci_wait_reg_clear(&port->regs, PX_TFD, ATA_SR_BSY | ATA_SR_DRQ, timeout_ms);
	if (res != SUCCESS) {
		return res;
	}

	unsigned long flags;
	spin_lock_irqsave(&port->lock, &flags);
	port->active_mask |= (1U << slot);
	io_write32(&port->regs, PX_CI, (1U << slot));
	spin_unlock_irqrestore(&port->lock, &flags);

	const int64_t rem = wait_event_timeout(
		&port->slots[slot].waitq,
		port->slots[slot].done,
		(time_ns_t)timeout_ms * 1000000ULL
	);

	spin_lock_irqsave(&port->lock, &flags);
	bool done = port->slots[slot].done;
	int err = port->slots[slot].error;
	port->active_mask &= ~(1U << slot);
	spin_unlock_irqrestore(&port->lock, &flags);

	if (!done && rem == 0) {
		return -ETIME;
	}

	return err;
}

void ahci_port_irq(struct ahci_port *port) {
	const uint32_t px_is = io_read32(&port->regs, PX_IS);
	if (!px_is) {
		return;
	}

	io_write32(&port->regs, PX_IS, px_is);

	bool has_err = (px_is & PX_IS_ERR_MASK) != 0;
	const uint32_t ci = io_read32(&port->regs, PX_CI);

	unsigned long flags;
	spin_lock_irqsave(&port->lock, &flags);
	uint32_t completed = port->active_mask & ~ci;
	if (has_err) {
		/* Wake all active slots with -EIO if a task-file/host bus error occurred */
		completed |= port->active_mask;
	}
	port->active_mask &= ~completed;

	for (int s = 0; s < AHCI_MAX_SLOTS; s++) {
		if (completed & (1U << s)) {
			port->slots[s].error = has_err ? -EIO : SUCCESS;
			port->slots[s].done = true;
		}
	}
	spin_unlock_irqrestore(&port->lock, &flags);

	for (int s = 0; s < AHCI_MAX_SLOTS; s++) {
		if (completed & (1U << s)) {
			wake_up(&port->slots[s].waitq);
		}
	}
}

static void ahci_build_fis_h2d(
	struct ahci_cmd_table *tbl,
	uint8_t cmd,
	uint64_t lba,
	uint16_t count
) {
	struct ahci_fis_h2d *fis = (struct ahci_fis_h2d *)tbl->cfis;
	memset(fis, 0, sizeof(*fis));

	fis->fis_type = FIS_TYPE_REG_H2D;
	fis->pmport_c = 0x80; /* Command bit = 1 */
	fis->command  = cmd;
	fis->device   = (uint8_t)(1 << 6); /* LBA mode */

	fis->lba0 = (uint8_t)(lba & 0xFF);
	fis->lba1 = (uint8_t)((lba >> 8) & 0xFF);
	fis->lba2 = (uint8_t)((lba >> 16) & 0xFF);
	fis->lba3 = (uint8_t)((lba >> 24) & 0xFF);
	fis->lba4 = (uint8_t)((lba >> 32) & 0xFF);
	fis->lba5 = (uint8_t)((lba >> 40) & 0xFF);

	fis->countl = (uint8_t)(count & 0xFF);
	fis->counth = (uint8_t)((count >> 8) & 0xFF);
}

static int ahci_identify(struct ahci_port *port, uint16_t *id_buf) {
	int slot = ahci_alloc_slot(port);
	if (slot < 0) {
		return slot;
	}

	struct ahci_cmd_header *hdr = &port->cmd_list[slot];
	struct ahci_cmd_table *tbl  = &port->cmd_tables[slot];

	memset(tbl, 0, sizeof(*tbl));
	hdr->flags = (uint16_t)(sizeof(struct ahci_fis_h2d) / sizeof(uint32_t));
	hdr->prdtl = 1;
	hdr->prdbc = 0;

	tbl->prdt[0].dba  = (uint32_t)(port->id_scratch_phys & 0xFFFFFFFFULL);
	tbl->prdt[0].dbau = (uint32_t)((uint64_t)port->id_scratch_phys >> 32);
	tbl->prdt[0].dbc  = (ATA_SECTOR_SIZE - 1) | BIT(31);

	ahci_build_fis_h2d(tbl, ATA_CMD_IDENTIFY, 0, 0);

	int res = ahci_issue_slot(port, slot, AHCI_TIMEOUT_MS);
	if (res == SUCCESS) {
		memcpy(id_buf, port->id_scratch, ATA_SECTOR_SIZE);
	}

	ahci_free_slot(port, slot);
	return res;
}

static int ahci_transfer_vecs(
	struct ahci_port *port,
	bool is_write,
	sector_t lba,
	const struct bio_vec *vecs,
	unsigned int nr_vecs,
	uint16_t nr_sectors
) {
	const bool lba48 = port->ata.info.lba48;

	const int slot = ahci_alloc_slot(port);
	if (slot < 0) {
		return slot;
	}

	struct ahci_cmd_header *hdr = &port->cmd_list[slot];
	struct ahci_cmd_table *tbl  = &port->cmd_tables[slot];
	memset(tbl, 0, sizeof(*tbl));

	for (unsigned int i = 0; i < nr_vecs; i++) {
		paddr_t phys = (paddr_t)page_to_phys(vecs[i].page) + vecs[i].offset;

		tbl->prdt[i].dba  = (uint32_t)(phys & 0xFFFFFFFFULL);
		tbl->prdt[i].dbau = (uint32_t)((uint64_t)phys >> 32);
		tbl->prdt[i].dbc  = (uint32_t)(vecs[i].len - 1);
	}

	tbl->prdt[nr_vecs - 1].dbc |= BIT(31);

	uint8_t cmd;
	if (lba48) {
		cmd = is_write ? ATA_CMD_WRITE_DMA_EXT : ATA_CMD_READ_DMA_EXT;
	} else {
		cmd = is_write ? ATA_CMD_WRITE_DMA : ATA_CMD_READ_DMA;
	}

	hdr->flags = (uint16_t)(
		(sizeof(struct ahci_fis_h2d) / sizeof(uint32_t))
		| (is_write ? AHCI_CMD_WRITE : 0)
	);

	hdr->prdtl = (uint16_t)nr_vecs;
	hdr->prdbc = 0;

	ahci_build_fis_h2d(tbl, cmd, lba, nr_sectors);

	int res = ahci_issue_slot(port, slot, AHCI_TIMEOUT_MS);
	ahci_free_slot(port, slot);
	return res;
}

static int ahci_validate_bio(const struct ata_device *ata, const struct bio *bio) {
	if (!bio->vecs || bio->nr_vecs == 0 || bio->nr_sectors == 0 ||
	    ata->info.sec_size == 0) {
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

static int ahci_submit(struct ata_device *ata, struct request *req) {
	struct ahci_port *port = container_of(ata, struct ahci_port, ata);
	bool is_write;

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
		int res = ahci_validate_bio(ata, bio);
		if (res != SUCCESS) {
			return res;
		}
	}

	uint32_t sec_size = ata->info.sec_size;
	unsigned int max_cmd_sectors = ata->info.lba48 ? 65535U : 255U;

	for (struct bio *bio = req->bio_list; bio; bio = bio->next) {
		sector_t lba = bio->sector;
		unsigned int idx = 0;

		while (idx < bio->nr_vecs) {
			unsigned int batch_vecs = 0;
			unsigned int batch_secs = 0;

			while (idx + batch_vecs < bio->nr_vecs && batch_vecs < AHCI_MAX_PRDT) {
				unsigned int v_secs = bio->vecs[idx + batch_vecs].len / sec_size;
				if (batch_secs + v_secs > max_cmd_sectors) {
					break;
				}
				batch_secs += v_secs;
				batch_vecs++;
			}

			int res = ahci_transfer_vecs(
				port,
				is_write,
				lba,
				&bio->vecs[idx],
				batch_vecs,
				(uint16_t)batch_secs
			);

			if (res != SUCCESS) {
				return res;
			}

			lba += batch_secs;
			idx += batch_vecs;
		}
	}

	return SUCCESS;
}

static int ahci_flush(struct ata_device *ata) {
	struct ahci_port *port = container_of(ata, struct ahci_port, ata);
	uint8_t cmd = ata->info.lba48 ? ATA_CMD_CACHE_FLUSH_EXT : ATA_CMD_CACHE_FLUSH;

	int slot = ahci_alloc_slot(port);
	if (slot < 0) {
		return slot;
	}

	struct ahci_cmd_header *hdr = &port->cmd_list[slot];
	struct ahci_cmd_table *tbl  = &port->cmd_tables[slot];

	memset(tbl, 0, sizeof(*tbl));
	hdr->flags = (uint16_t)(sizeof(struct ahci_fis_h2d) / sizeof(uint32_t));
	hdr->prdtl = 0;
	hdr->prdbc = 0;

	ahci_build_fis_h2d(tbl, cmd, 0, 0);

	int res = ahci_issue_slot(port, slot, AHCI_TIMEOUT_MS);
	ahci_free_slot(port, slot);
	return res;
}

const struct ata_transport_ops ahci_transport_ops = {
	.submit = ahci_submit,
	.flush  = ahci_flush,
};

int ahci_port_probe(struct ahci_hba *hba, uint8_t port_num, struct ahci_port **out_port) {
	io_region_t regs = {
		.type = IO_TYPE_MMIO,
		.mmio_base = (vaddr_t)((uintptr_t)hba->abar_map_base + AHCI_PORT_BASE(port_num)),
	};

	uint32_t ssts = io_read32(&regs, PX_SSTS);
	uint8_t det = (uint8_t)(ssts & 0x0F);
	uint8_t ipm = (uint8_t)((ssts >> 8) & 0x0F);
	if (det != 3 || ipm != 1) {
		return -ENODEV;
	}

	uint32_t sig = io_read32(&regs, PX_SIG);
	if (sig != SATA_SIG_ATA) {
		return -ENODEV;
	}

	struct ahci_port *port = kzalloc(sizeof(*port));
	if (!port) {
		return -ENOMEM;
	}

	port->hba = hba;
	port->port_num = port_num;
	port->regs = regs;
	port->ata.type = ATA_DEV_SATA;
	port->ata.ops = &ahci_transport_ops;
	port->ata.priv = port;

	spinlock_init(&port->lock);
	wait_queue_head_init(&port->slot_waitq);
	for (int i = 0; i < AHCI_MAX_SLOTS; i++) {
		wait_queue_head_init(&port->slots[i].waitq);
	}

	int res = ahci_stop_cmd(port);
	if (res != SUCCESS) {
		kfree(port);
		return res;
	}

	res = ahci_port_init_dma(port);
	if (res != SUCCESS) {
		kfree(port);
		return res;
	}

	res = ahci_start_cmd(port);
	if (res != SUCCESS) {
		ahci_port_free_dma(port);
		kfree(port);
		return res;
	}

	hba->ports[port_num] = port;

	uint16_t id_buf[ATA_WORDS_PER_SEC];
	res = ahci_identify(port, id_buf);
	if (res != SUCCESS) {
		ahci_port_release(port);
		hba->ports[port_num] = NULL;
		return res;
	}

	ata_parse_identify(&port->ata.info, id_buf);
	if (port->ata.info.sectors == 0) {
		ahci_port_release(port);
		hba->ports[port_num] = NULL;
		return -ENODEV;
	}

	port->present = true;
	*out_port = port;
	return SUCCESS;
}

void ahci_port_release(struct ahci_port *port) {
	if (!port) {
		return;
	}

	if (port->present) {
		ata_unregister_disk(&port->ata);
		port->present = false;
	}

	io_write32(&port->regs, PX_IE, 0);
	(void)ahci_stop_cmd(port);
	ahci_port_free_dma(port);
	kfree(port);
}
