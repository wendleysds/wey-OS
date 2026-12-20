#include <kernel/init.h>
#include <kernel/printk.h>
#include <device/pci.h>
#include <def/errno.h>
#include <mm/iomem.h>
#include <mm/kheap.h>

#include "ide_internal.h"

static int ide_disk_counter = 0;

static void ide_release_channel(struct ide_channel *ch){
	if (!ch) {
		return;
	}

	for (int d = 0; d < 2; d++) {
		if (ch->devices[d].present) {
			ata_unregister_disk(&ch->devices[d].ata);
			ch->devices[d].present = false;
		}
	}

	if (ch->irq_registered) {
		interrupt_unregister(ch->irq, ide_irq_handler, ch);
		ch->irq_registered = false;
	}

	if (ch->io_map_base) {
		iounmap((void __iomem *)ch->io_map_base);
		ch->io_map_base = 0;
	}

	if (ch->ctrl_map_base) {
		iounmap((void __iomem *)ch->ctrl_map_base);
		ch->ctrl_map_base = 0;
	}
}

static int ide_setup_channel_regions(struct pci_device *pdev, struct ide_channel *ch, int idx){
	const bool native = (pdev->prog_if & (idx == 0 ? 0x01 : 0x04)) != 0;

	if (!native) {
		ch->io_reg.type = IO_TYPE_PIO;
		ch->io_reg.pio_base = (idx == 0) ? IDE_PRI_IO : IDE_SEC_IO;
		ch->ctrl_reg.type = IO_TYPE_PIO;
		ch->ctrl_reg.pio_base = (idx == 0) ? IDE_PRI_CTRL : IDE_SEC_CTRL;
		ch->irq = (idx == 0) ? IDE_PRI_IRQ : IDE_SEC_IRQ;
		return SUCCESS;
	}

	struct pci_bar *io_bar = &pdev->header.general.bars[idx * 2];
	struct pci_bar *ctrl_bar = &pdev->header.general.bars[idx * 2 + 1];
	if (io_bar->type == PCI_BAR_UNUSED || ctrl_bar->type == PCI_BAR_UNUSED ||
	    io_bar->base == 0 || ctrl_bar->base == 0 ||
	    io_bar->size < 8 || ctrl_bar->size < 4) {
		return -ENODEV;
	}

	if (io_bar->type == PCI_BAR_IO) {
		ch->io_reg.type = IO_TYPE_PIO;
		ch->io_reg.pio_base = (uint16_t)io_bar->base;
	} else {
		void __iomem *v = ioremap((paddr_t)io_bar->base, (size_t)io_bar->size);
		if (!v) {
			return -ENOMEM;
		}
		ch->io_map_base = (vaddr_t)v;
		ch->io_reg.type = IO_TYPE_MMIO;
		ch->io_reg.mmio_base = (vaddr_t)v;
	}

	if (ctrl_bar->type == PCI_BAR_IO) {
		ch->ctrl_reg.type = IO_TYPE_PIO;
		ch->ctrl_reg.pio_base = (uint16_t)(ctrl_bar->base + 2);
	} else {
		void __iomem *v = ioremap((paddr_t)ctrl_bar->base, (size_t)ctrl_bar->size);
		if (!v) {
			ide_release_channel(ch);
			return -ENOMEM;
		}
		ch->ctrl_map_base = (vaddr_t)v;
		ch->ctrl_reg.type = IO_TYPE_MMIO;
		ch->ctrl_reg.mmio_base = (vaddr_t)((uintptr_t)v + 2);
	}

	ch->irq = pdev->header.general.irq_line;
	return SUCCESS;
}

static int ide_pci_probe(struct device *dev){
	struct pci_device *pdev = to_pci_device(dev);
	int res = pci_enable_device(pdev);
	if (IS_ERR_VALUE(res)) {
		return res;
	}

	struct ide_controller *ctrl = kzalloc(sizeof(*ctrl));
	if (!ctrl) {
		return -ENOMEM;
	}

	ctrl->pdev = pdev;
	dev->driver_data = ctrl;

	pr_info("IDE: PCI controller %04x:%04x (prog_if=0x%02x)\n",
		pdev->vendor_id, pdev->device_id, pdev->prog_if
	);

	uint16_t id_buf[ATA_WORDS_PER_SEC];
	int disks_found = 0;

	for (int c = 0; c < 2; c++) {
		struct ide_channel *ch = &ctrl->channels[c];
		bool ch_has_disk = false;

		if (ide_setup_channel_regions(pdev, ch, c) != SUCCESS) {
			continue;
		}

		mutex_init(&ch->io_lock);
		spinlock_init(&ch->irq_lock);
		wait_queue_head_init(&ch->waitq);

		for (int d = 0; d < 2; d++) {
			struct ide_device *idev = &ch->devices[d];
			idev->ch = ch;
			idev->drive = (uint8_t)d;
			idev->ata.type = ATA_DEV_PATA;
			idev->ata.ops = &ide_transport_ops;
			idev->ata.priv = idev;

			if (ide_identify(idev, id_buf) != SUCCESS) {
				continue;
			}

			if (!ch->irq_registered) {
				if (interrupt_register(ch->irq, ide_irq_handler, ch) == SUCCESS) {
					interrupt_unmask(ch->irq);
					ch->irq_registered = true;
				}
			}

			ata_parse_identify(&idev->ata.info, id_buf);
			if (idev->ata.info.sectors == 0) {
				continue;
			}

			pr_info("IDE: ch%d drive%d: \"%s\" (%llu sectors)\n",
				c, d, idev->ata.info.model,
				(unsigned long long)idev->ata.info.sectors
			);

			res = ata_register_disk(
				&idev->ata, ATA_MAJOR_IDE,
				"hd", ide_disk_counter++
			);

			if (res != SUCCESS) {
				continue;
			}

			idev->present = true;
			ch_has_disk = true;
			disks_found++;
		}

		if (!ch_has_disk) {
			ide_release_channel(ch);
		}
	}

	if (disks_found == 0) {
		pr_info("IDE: no drives attached to controller %04x:%04x\n",
			pdev->vendor_id, pdev->device_id
		);
	}

	return SUCCESS;
}

static int ide_pci_remove(struct device *dev){
	struct ide_controller *ctrl = (struct ide_controller *)dev->driver_data;
	if (!ctrl) {
		return SUCCESS;
	}

	for (int c = 0; c < 2; c++) {
		ide_release_channel(&ctrl->channels[c]);
	}

	kfree(ctrl);
	dev->driver_data = NULL;
	return SUCCESS;
}

static const struct pci_device_id ide_pci_ids[] = {
	{
		.vendor   = PCI_ANY_ID,
		.device   = PCI_ANY_ID,
		.class    = 0x01,
		.subclass = 0x01,
		.prog_if  = PCI_ANY_CLASS,
	},
	{ 0 }
};

static struct pci_driver ide_pci_driver = {
	.driver = {
		.name   = "ata-ide",
		.probe  = ide_pci_probe,
		.remove = ide_pci_remove,
	},
	.id_table = ide_pci_ids,
};

static __init int ide_init(void){
	return pci_register_driver(&ide_pci_driver);
}

device_initcall(ide_init);
