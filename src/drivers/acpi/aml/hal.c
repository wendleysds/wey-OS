#include <kernel/acpi/hal.h>
#include <lib/string.h>

#include "internal/debug.h"

static aml_hal_ops_t g_hal_ops = {0};

void aml_hal_register(const aml_hal_ops_t *ops) {
	if (ops) {
		g_hal_ops = *ops;
	} else {
		memset(&g_hal_ops, 0, sizeof(g_hal_ops));
	}
}

bool aml_hal_mmio_read(uint64_t addr, size_t width, uint64_t *out) {
	if (!g_hal_ops.mmio_read) {
		aml_debug("hal: mmio_read not registered (addr=%#llx, width=%zu)\n",
			(unsigned long long)addr, width);
		return false;
	}
	return g_hal_ops.mmio_read(addr, width, out);
}

bool aml_hal_mmio_write(uint64_t addr, size_t width, uint64_t val) {
	if (!g_hal_ops.mmio_write) {
		aml_debug("hal: mmio_write not registered (addr=%#llx, width=%zu)\n",
			(unsigned long long)addr, width);
		return false;
	}
	return g_hal_ops.mmio_write(addr, width, val);
}

bool aml_hal_io_read(uint16_t port, size_t width, uint64_t *out) {
	if (!g_hal_ops.io_read) {
		aml_debug("hal: io_read not registered (port=%#x, width=%zu)\n",
			port, width);
		return false;
	}
	return g_hal_ops.io_read(port, width, out);
}

bool aml_hal_io_write(uint16_t port, size_t width, uint64_t val) {
	if (!g_hal_ops.io_write) {
		aml_debug("hal: io_write not registered (port=%#x, width=%zu)\n",
			port, width);
		return false;
	}
	return g_hal_ops.io_write(port, width, val);
}

bool aml_hal_pci_read(uint16_t seg, uint8_t bus, uint8_t dev, uint8_t func, uint32_t offset, size_t width, uint64_t *out) {
	if (!g_hal_ops.pci_read) {
		aml_debug("hal: pci_read not registered (%04x:%02x:%02x.%u +%#x, width=%zu)\n",
			seg, bus, dev, func, offset, width);
		return false;
	}
	return g_hal_ops.pci_read(seg, bus, dev, func, offset, width, out);
}

bool aml_hal_pci_write(uint16_t seg, uint8_t bus, uint8_t dev, uint8_t func, uint32_t offset, size_t width, uint64_t val) {
	if (!g_hal_ops.pci_write) {
		aml_debug("hal: pci_write not registered (%04x:%02x:%02x.%u +%#x, width=%zu)\n",
			seg, bus, dev, func, offset, width);
		return false;
	}
	return g_hal_ops.pci_write(seg, bus, dev, func, offset, width, val);
}
