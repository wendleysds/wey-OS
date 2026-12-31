#include <kernel/init.h>
#include <kernel/acpi/hal.h>
#include <device/pci.h>
#include <io/mmio.h>
#include <io/ports.h>
#include <mm/kmap.h>
#include <mm/iomem.h>
#include <mm/page.h>

static bool mmio_read(uint64_t addr, size_t width, uint64_t *out){
	vaddr_t __iomem vaddr = (vaddr_t)ioremap(addr, width);
    if(!vaddr) return false;

    switch(width){
        case 1: *out = mmio_read8(vaddr); break;
        case 2: *out = mmio_read16(vaddr); break;
        case 4: *out = mmio_read32(vaddr); break;
        case 8: {
            uint32_t low = mmio_read32(vaddr);
            uint32_t high = mmio_read32(vaddr + 4);
            *out = (uint64_t)high << 32 | low;
            break;
        }
        default: iounmap((void*)vaddr); return false;
    }

    iounmap((void*)vaddr);
    return true;
}

static bool mmio_write(uint64_t addr, size_t width, uint64_t val){
    vaddr_t __iomem vaddr = (vaddr_t)ioremap(addr, width);
    if(!vaddr) return false;

    switch(width){
        case 1: mmio_write8(vaddr, val); break;
        case 2: mmio_write16(vaddr, val); break;
        case 4: mmio_write32(vaddr, val); break;
        case 8: {
            uint32_t low = (uint32_t)val;
            uint32_t high = (uint32_t)(val >> 32);
            mmio_write32(vaddr, low);
            mmio_write32(vaddr + 4, high);
            break;
        }
        default: iounmap((void*)vaddr); return false;
    }

    iounmap((void*)vaddr);
    return true;
}

static bool io_read(uint16_t port, size_t width, uint64_t *out){
	switch(width){
        case 1: *out = port_read8(port); break;
        case 2: *out = port_read16(port); break;
        case 4: *out = port_read32(port); break;
        case 8: {
            uint32_t low = port_read32(port);
            uint32_t high = port_read32(port + 4);
            *out = (uint64_t)high << 32 | low;
            break;
        }
        default: return false;
    }
    return true;
}

static bool io_write(uint16_t port, size_t width, uint64_t val){
	switch(width){
        case 1: port_write8(port, val); break;
        case 2: port_write16(port, val); break;
        case 4: port_write32(port, val); break;
        case 8: {
            uint32_t low = (uint32_t)val;
            uint32_t high = (uint32_t)(val >> 32);
            port_write32(port, low);
            port_write32(port + 4, high);
            break;
        }
        default: return false;
    }
    return true;
}

static bool pci_read(uint16_t seg, uint8_t bus, uint8_t dev, uint8_t func, uint32_t offset, size_t width, uint64_t *out){
	switch(width){
        case 1: *out = pci_raw_read8(bus, dev, func, offset); break;
        case 2: *out = pci_raw_read16(bus, dev, func, offset); break;
        case 4: *out = pci_raw_read32(bus, dev, func, offset); break;
        case 8: {
            uint32_t low = pci_raw_read32(bus, dev, func, offset);
            uint32_t high = pci_raw_read32(bus, dev, func, offset + 4);
            *out = (uint64_t)high << 32 | low;
            break;
        }
        default: return false;
    }
    return true;
}

static bool pci_write(uint16_t seg, uint8_t bus, uint8_t dev, uint8_t func, uint32_t offset, size_t width, uint64_t val){
	switch(width){
        case 1: pci_raw_write8(bus, dev, func, offset, val); break;
        case 2: pci_raw_write16(bus, dev, func, offset, val); break;
        case 4: pci_raw_write32(bus, dev, func, offset, val); break;
        case 8: {
            uint32_t low = (uint32_t)val;
            uint32_t high = (uint32_t)(val >> 32);
            pci_raw_write32(bus, dev, func, offset, low);
            pci_raw_write32(bus, dev, func, offset + 4, high);
            break;
        }
        default: return false;
    }
    return true;
}

void __init acpi_set_default_ops() {
	const aml_hal_ops_t hal_ops = {
		.mmio_read = mmio_read,
		.mmio_write = mmio_write,
		.io_read = io_read,
		.io_write = io_write,
		.pci_read = pci_read,
		.pci_write = pci_write,
	};

	aml_hal_register(&hal_ops);
}
