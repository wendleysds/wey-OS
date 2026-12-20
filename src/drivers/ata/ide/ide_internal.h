#ifndef _ATA_IDE_INTERNAL_H
#define _ATA_IDE_INTERNAL_H

#include <device/pci.h>
#include <io/region.h>
#include <kernel/clock.h>
#include <kernel/interrupt.h>
#include <kernel/wait.h>
#include <sync/mutex.h>
#include <sync/spinlock.h>

#include "../internal.h"

/* IDE Task File Register offsets (relative to io_reg) */
#define IDE_REG_DATA       0x00
#define IDE_REG_ERROR      0x01
#define IDE_REG_FEATURES   0x01
#define IDE_REG_SECCOUNT0  0x02
#define IDE_REG_LBA0       0x03
#define IDE_REG_LBA1       0x04
#define IDE_REG_LBA2       0x05
#define IDE_REG_HDDEVSEL   0x06
#define IDE_REG_COMMAND    0x07
#define IDE_REG_STATUS     0x07

/* IDE Control Register bits (ctrl_reg offset 0) */
#define IDE_CTRL_NIEN      0x02
#define IDE_CTRL_SRST      0x04

/* Compatibility mode defaults */
#define IDE_PRI_IO         0x1F0
#define IDE_PRI_CTRL       0x3F6
#define IDE_PRI_IRQ        14

#define IDE_SEC_IO         0x170
#define IDE_SEC_CTRL       0x376
#define IDE_SEC_IRQ        15

#define IDE_TIMEOUT_MS     15000U
#define IDE_POLL_TRIES     100000

struct ide_channel;

struct ide_device {
	struct ata_device ata;
	struct ide_channel *ch;
	uint8_t drive;         /* 0 = Master, 1 = Slave */
	bool present;
};

struct ide_channel {
	io_region_t io_reg;
	io_region_t ctrl_reg;
	vaddr_t io_map_base;   /* Base virtual address for iounmap() */
	vaddr_t ctrl_map_base; /* Base virtual address for iounmap() */
	uint8_t irq;
	bool irq_registered;

	struct mutex io_lock;  /* Serializes Master & Slave on this channel */
	spinlock_t irq_lock;
	struct wait_queue_head waitq;
	volatile bool irq_pending;
	volatile bool irq_done;

	struct ide_device devices[2];
};

struct ide_controller {
	struct pci_device *pdev;
	struct ide_channel channels[2];
};

extern const struct ata_transport_ops ide_transport_ops;

void ide_irq_handler(struct irq_info *info);
int ide_identify(struct ide_device *dev, uint16_t *id_buf);

#endif
