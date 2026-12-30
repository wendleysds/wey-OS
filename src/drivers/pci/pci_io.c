#include <device/pci.h>
#include <io/ports.h>

#include "internal.h"

// Mechanism #1
#define PCI_LEGACY_ADDRESS_PORT 0xCF8
#define PCI_LEGACY_DATA_PORT    0xCFC

static inline void pci_encode_address(uint8_t bus, uint8_t device, uint8_t function, uint16_t offset){
	uint32_t address = (uint32_t)(
		((uint32_t)bus << 16) |
		((uint32_t)(device & 0x1F) << 11) |
		((uint32_t)(function & 0x07) << 8) |
		(offset & 0xFC) |
		((uint32_t)0x80000000)
	);
	
	outl(PCI_LEGACY_ADDRESS_PORT, address);
}

static uint32_t pci_config_legacy_read_32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
	pci_encode_address(bus, slot, func, offset);
	return inl(PCI_LEGACY_DATA_PORT);
}

static uint16_t pci_config_legacy_read_16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
	pci_encode_address(bus, slot, func, offset);
	return inw(PCI_LEGACY_DATA_PORT);
}

static uint8_t pci_config_legacy_read_8(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
	pci_encode_address(bus, slot, func, offset);
	return inb(PCI_LEGACY_DATA_PORT);
}	

static void pci_config_legacy_write_32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t value){
	pci_encode_address(bus, slot, func, offset);
	outl(PCI_LEGACY_DATA_PORT, value);
}

static void pci_config_legacy_write_16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint16_t value){
	pci_encode_address(bus, slot, func, offset);
	outw(PCI_LEGACY_DATA_PORT, value);
}

static void pci_config_legacy_write_8(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint8_t value){
	pci_encode_address(bus, slot, func, offset);
	outb(PCI_LEGACY_DATA_PORT, value);
}

// Use legacy by defaul
struct pci_config_ops pci_config_ops = {
	.read8   = pci_config_legacy_read_8,
	.read16  = pci_config_legacy_read_16,
	.read32  = pci_config_legacy_read_32,
	.write8  = pci_config_legacy_write_8,
	.write16 = pci_config_legacy_write_16,
	.write32 = pci_config_legacy_write_32
};

void pci_set_config_ops(const struct pci_config_ops *ops) {
	memcpy(&pci_config_ops, ops, sizeof(struct pci_config_ops));
}

uint8_t pci_read8(struct pci_device *dev, uint16_t offset){
	return dev->bus->config->read8(
		dev->bus_num,
		PCI_SLOT(dev->devfn),
		PCI_FUNC(dev->devfn),
		offset
	);
}

uint16_t pci_read16(struct pci_device *dev, uint16_t offset){
	return dev->bus->config->read16(
		dev->bus_num,
		PCI_SLOT(dev->devfn),
		PCI_FUNC(dev->devfn),
		offset
	);
}

uint32_t pci_read32(struct pci_device *dev, uint16_t offset){
	return dev->bus->config->read32(
		dev->bus_num,
		PCI_SLOT(dev->devfn),
		PCI_FUNC(dev->devfn),
		offset
	);
}

void pci_write8(struct pci_device *dev, uint16_t offset, uint8_t value){
	dev->bus->config->write8(
		dev->bus_num,
		PCI_SLOT(dev->devfn),
		PCI_FUNC(dev->devfn),
		offset,
		value
	);
}

void pci_write16(struct pci_device *dev, uint16_t offset, uint16_t value){
	dev->bus->config->write16(
		dev->bus_num,
		PCI_SLOT(dev->devfn),
		PCI_FUNC(dev->devfn),
		offset,
		value
	);
}

void pci_write32(struct pci_device *dev, uint16_t offset, uint32_t value){
	dev->bus->config->write32(
		dev->bus_num,
		PCI_SLOT(dev->devfn),
		PCI_FUNC(dev->devfn),
		offset,
		value
	);
}

// Raw functions
void pci_raw_write32(uint8_t bus, uint8_t device, uint8_t function, uint16_t offset, uint32_t value){
	pci_config_ops.write32(bus, device, function, offset, value);
}

void pci_raw_write16(uint8_t bus, uint8_t device, uint8_t function, uint16_t offset, uint16_t value){
	pci_config_ops.write16(bus, device, function, offset, value);
}

void pci_raw_write8(uint8_t bus, uint8_t device, uint8_t function, uint16_t offset, uint8_t value){
	pci_config_ops.write8(bus, device, function, offset, value);
}

uint32_t pci_raw_read32(uint8_t bus, uint8_t device, uint8_t function, uint16_t offset){
	return pci_config_ops.read32(bus, device, function, offset);
}

uint16_t pci_raw_read16(uint8_t bus, uint8_t device, uint8_t function, uint16_t offset){
	return pci_config_ops.read16(bus, device, function, offset);
}

uint8_t pci_raw_read8(uint8_t bus, uint8_t device, uint8_t function, uint16_t offset){
	return pci_config_ops.read8(bus, device, function, offset);
}