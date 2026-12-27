#include <def/errno.h>
#include <device/pci.h>
#include <kernel/init.h>
#include <kernel/printk.h>
#include <mm/iomem.h>
#include <mm/kheap.h>

#include "ahci_internal.h"

static int ahci_disk_counter = 0;

static void ahci_irq_handler(struct irq_info *info) {
	struct ahci_hba *hba = (struct ahci_hba *)info->device;
	if (!hba) {
		return;
	}

	const uint32_t hba_is = io_read32(&hba->regs, HBA_IS);
	if (hba_is == 0) {
		return;
	}

	const uint32_t handled = hba_is & hba->pi;
	for (uint8_t p = 0; p < AHCI_MAX_PORTS; p++) {
		if ((handled & (1U << p)) && hba->ports[p]) {
			ahci_port_irq(hba->ports[p]);
		}
	}

	io_write32(&hba->regs, HBA_IS, hba_is);
}

static void ahci_hba_release(struct ahci_hba *hba) {
	if (!hba) {
		return;
	}

	if (hba->abar_map_base) {
		uint32_t ghc = io_read32(&hba->regs, HBA_GHC);
		io_write32(&hba->regs, HBA_GHC, ghc & ~HBA_GHC_IE);
	}

	for (uint8_t p = 0; p < AHCI_MAX_PORTS; p++) {
		if (hba->ports[p]) {
			ahci_port_release(hba->ports[p]);
			hba->ports[p] = NULL;
		}
	}

	if (hba->irq_registered) {
		interrupt_unregister(hba->irq, ahci_irq_handler, hba);
		hba->irq_registered = false;
	}

	if (hba->abar_map_base) {
		iounmap((void __iomem *)hba->abar_map_base);
		hba->abar_map_base = 0;
	}

	kfree(hba);
}

static int ahci_pci_probe(struct device *dev) {
	struct pci_device *pdev = to_pci_device(dev);
	int res = pci_enable_device(pdev);
	if (IS_ERR_VALUE(res)) {
		return res;
	}

	res = pci_enable_bus_master(pdev);
	if (IS_ERR_VALUE(res)) {
		return res;
	}

	struct pci_bar *abar = &pdev->header.general.bars[5];
	if (abar->type != PCI_BAR_MEM32 && abar->type != PCI_BAR_MEM64) {
		return -ENODEV;
	}
	if (abar->base == 0 || abar->size < 0x100) {
		return -ENODEV;
	}

	void __iomem *v = ioremap((paddr_t)abar->base, (size_t)abar->size);
	if (!v) {
		return -ENOMEM;
	}

	struct ahci_hba *hba = kzalloc(sizeof(*hba));
	if (!hba) {
		iounmap(v);
		return -ENOMEM;
	}

	hba->pdev = pdev;
	hba->abar_map_base = (vaddr_t)v;
	hba->regs.type = IO_TYPE_MMIO;
	hba->regs.mmio_base = (vaddr_t)v;
	hba->irq = pdev->header.general.irq_line;
	dev->driver_data = hba;

	/* Enable AHCI mode */
	uint32_t ghc = io_read32(&hba->regs, HBA_GHC);
	io_write32(&hba->regs, HBA_GHC, ghc | HBA_GHC_AE);

	hba->cap = io_read32(&hba->regs, HBA_CAP);
	hba->pi  = io_read32(&hba->regs, HBA_PI);
	hba->nr_slots = (uint8_t)(((hba->cap >> 8) & 0x1F) + 1);

	res = interrupt_register(hba->irq, ahci_irq_handler, hba);
	if (IS_ERR_VALUE(res)) {
		ahci_hba_release(hba);
		dev->driver_data = NULL;
		return res;
	}
	interrupt_unmask(hba->irq);
	hba->irq_registered = true;

	/* Enable global HBA interrupts before probing ports */
	io_write32(&hba->regs, HBA_IS, 0xFFFFFFFFU);
	ghc = io_read32(&hba->regs, HBA_GHC);
	io_write32(&hba->regs, HBA_GHC, ghc | HBA_GHC_IE);

	pr_info("AHCI: PCI controller %04x:%04x (slots=%u, pi=0x%08x, irq=%u)\n",
		pdev->vendor_id, pdev->device_id, hba->nr_slots, hba->pi, hba->irq);

	int disks_found = 0;
	for (uint8_t p = 0; p < AHCI_MAX_PORTS; p++) {
		if (!(hba->pi & (1U << p))) {
			continue;
		}

		struct ahci_port *port = NULL;
		if (ahci_port_probe(hba, p, &port) != SUCCESS) {
			continue;
		}

		res = ata_register_disk(&port->ata, ATA_MAJOR_AHCI, "sd",
					ahci_disk_counter++);
		if (res != SUCCESS) {
			ahci_port_release(port);
			hba->ports[p] = NULL;
			continue;
		}

		disks_found++;
		pr_info("AHCI: port%u: \"%s\" (%llu sectors, ncq=%d)\n",
			p, port->ata.info.model,
			(unsigned long long)port->ata.info.sectors,
			port->ata.info.ncq ? 1 : 0);
	}

	if (disks_found == 0) {
		pr_info("AHCI: no SATA drives attached to controller %04x:%04x\n",
			pdev->vendor_id, pdev->device_id);
	}

	return SUCCESS;
}

static int ahci_pci_remove(struct device *dev) {
	struct ahci_hba *hba = (struct ahci_hba *)dev->driver_data;
	if (!hba) {
		return SUCCESS;
	}

	ahci_hba_release(hba);
	dev->driver_data = NULL;
	return SUCCESS;
}

static const struct pci_device_id ahci_pci_ids[] = {
	{
		.vendor   = PCI_ANY_ID,
		.device   = PCI_ANY_ID,
		.class    = 0x01,
		.subclass = 0x06,
		.prog_if  = 0x01,
	},
	{ 0 }
};

static struct pci_driver ahci_pci_driver = {
	.driver = {
		.name   = "ata-ahci",
		.probe  = ahci_pci_probe,
		.remove = ahci_pci_remove,
	},
	.id_table = ahci_pci_ids,
};

static __init int ahci_init(void) {
	return pci_register_driver(&ahci_pci_driver);
}

device_initcall(ahci_init);
