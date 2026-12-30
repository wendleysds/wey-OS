#ifndef _PCI_INTERNAL_H
#define _PCI_INTERNAL_H

#include <device/pci.h>
#include <lib/string.h>

extern struct pci_config_ops pci_config_ops;
extern struct bus_type pci_bus_type;

struct pci_bus *pci_alloc_bus(const struct pci_config_ops *ops);
struct pci_bus *pci_find_bus(uint8_t number);
void pci_add_bus(struct pci_bus *bus);

int pci_scan_bridge(struct pci_bus *parent, struct pci_device *dev);
void pci_set_config_ops(const struct pci_config_ops *ops);

const struct pci_device_id *pci_match_id(
	struct pci_device *dev,
	const struct pci_device_id *ids
);

int pci_driver_match(struct device *dev, struct device_driver *drv);

#endif