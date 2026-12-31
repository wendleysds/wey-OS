#include <device/pci.h>
#include <io/ports.h>

#include "internal.h"

// Mechanism #1
#define PCI_LEGACY_ADDRESS_PORT 0xCF8
#define PCI_LEGACY_DATA_PORT    0xCFC

// Use legacy by defaul
struct pci_config pci_raw_config = {
	.address_region = {
		.type = IO_TYPE_PIO,
		.pio_base = PCI_LEGACY_ADDRESS_PORT,
	},
	.data_region = {
		.type = IO_TYPE_PIO,
		.pio_base = PCI_LEGACY_DATA_PORT,
	}
};

void pci_set_raw_config(const struct pci_config *config) {
	pci_raw_config = *config;
}

static void pci_prepare_operation(const struct pci_config *config, uint8_t bus, uint8_t device, uint8_t function, uint16_t offset){
	const uint32_t address = (uint32_t)(
		((uint32_t)bus << 16) |
		((uint32_t)(device & 0x1F) << 11) |
		((uint32_t)(function & 0x07) << 8) |
		(offset & 0xFC) |
		((uint32_t)0x80000000)
	);
	io_write32(&config->address_region, 0, address);
}

static void pci_config_write32(const struct pci_config *config, uint8_t bus, uint8_t device, uint8_t function, uint16_t offset, uint32_t value){
	pci_prepare_operation(config, bus, device, function, offset);
	io_write32(&config->data_region, 0, value);
}

static void pci_config_write16(const struct pci_config *config, uint8_t bus, uint8_t device, uint8_t function, uint16_t offset, uint16_t value){
	pci_prepare_operation(config, bus, device, function, offset);
	io_write16(&config->data_region, 0, value);
}

static void pci_config_write8(const struct pci_config *config, uint8_t bus, uint8_t device, uint8_t function, uint16_t offset, uint8_t value){
	pci_prepare_operation(config, bus, device, function, offset);
	io_write8(&config->data_region, 0, value);
}

static uint32_t pci_config_read32(const struct pci_config *config, uint8_t bus, uint8_t device, uint8_t function, uint16_t offset){
	pci_prepare_operation(config, bus, device, function, offset);
	return io_read32(&config->data_region, 0);
}

static uint16_t pci_config_read16(const struct pci_config *config, uint8_t bus, uint8_t device, uint8_t function, uint16_t offset){
	pci_prepare_operation(config, bus, device, function, offset);
	return io_read16(&config->data_region, 0);
}

static uint8_t pci_config_read8(const struct pci_config *config, uint8_t bus, uint8_t device, uint8_t function, uint16_t offset){
	pci_prepare_operation(config, bus, device, function, offset);
	return io_read8(&config->data_region, 0);
}

uint8_t pci_read8(struct pci_device *dev, uint16_t offset){
	return pci_config_read8(&dev->bus->config,
		dev->bus_num,
		PCI_SLOT(dev->devfn),
		PCI_FUNC(dev->devfn),
		offset
	);
}

uint16_t pci_read16(struct pci_device *dev, uint16_t offset){
	return pci_config_read16(&dev->bus->config,
		dev->bus_num,
		PCI_SLOT(dev->devfn),
		PCI_FUNC(dev->devfn),
		offset
	);
}

uint32_t pci_read32(struct pci_device *dev, uint16_t offset){
	return pci_config_read32(&dev->bus->config,
		dev->bus_num,
		PCI_SLOT(dev->devfn),
		PCI_FUNC(dev->devfn),
		offset
	);
}

void pci_write8(struct pci_device *dev, uint16_t offset, uint8_t value){
	pci_config_write8(&dev->bus->config,
		dev->bus_num,
		PCI_SLOT(dev->devfn),
		PCI_FUNC(dev->devfn),
		offset,
		value
	);
}

void pci_write16(struct pci_device *dev, uint16_t offset, uint16_t value){
	pci_config_write16(&dev->bus->config,
		dev->bus_num,
		PCI_SLOT(dev->devfn),
		PCI_FUNC(dev->devfn),
		offset,
		value
	);
}

void pci_write32(struct pci_device *dev, uint16_t offset, uint32_t value){
	pci_config_write32(&dev->bus->config,
		dev->bus_num,
		PCI_SLOT(dev->devfn),
		PCI_FUNC(dev->devfn),
		offset,
		value
	);
}

// Raw functions
void pci_raw_write32(uint8_t bus, uint8_t device, uint8_t function, uint16_t offset, uint32_t value){
	return pci_config_write32(&pci_raw_config, bus, device, function, offset, value);
}

void pci_raw_write16(uint8_t bus, uint8_t device, uint8_t function, uint16_t offset, uint16_t value){
	return pci_config_write16(&pci_raw_config, bus, device, function, offset, value);
}

void pci_raw_write8(uint8_t bus, uint8_t device, uint8_t function, uint16_t offset, uint8_t value){
	return pci_config_write8(&pci_raw_config, bus, device, function, offset, value);
}

uint32_t pci_raw_read32(uint8_t bus, uint8_t device, uint8_t function, uint16_t offset){
	return pci_config_read32(&pci_raw_config, bus, device, function, offset);
}

uint16_t pci_raw_read16(uint8_t bus, uint8_t device, uint8_t function, uint16_t offset){
	return pci_config_read16(&pci_raw_config, bus, device, function, offset);
}

uint8_t pci_raw_read8(uint8_t bus, uint8_t device, uint8_t function, uint16_t offset){
	return pci_config_read8(&pci_raw_config, bus, device, function, offset);
}
