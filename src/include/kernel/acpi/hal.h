#ifndef __ACPI_HAL_H
#define __ACPI_HAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Abstracted to HAL ops into a struct.
 * This allows us to mock the AML driver/code outside the
 * kernel for tests.
 */
typedef struct {
	bool (*mmio_read)(uint64_t addr, size_t width, uint64_t *out);
	bool (*mmio_write)(uint64_t addr, size_t width, uint64_t val);
	bool (*io_read)(uint16_t port, size_t width, uint64_t *out);
	bool (*io_write)(uint16_t port, size_t width, uint64_t val);
	bool (*pci_read)(uint16_t seg, uint8_t bus, uint8_t dev, uint8_t func, uint32_t offset, size_t width, uint64_t *out);
	bool (*pci_write)(uint16_t seg, uint8_t bus, uint8_t dev, uint8_t func, uint32_t offset, size_t width, uint64_t val);
} aml_hal_ops_t;

void aml_hal_register(const aml_hal_ops_t *ops);

bool aml_hal_mmio_read(uint64_t addr, size_t width, uint64_t *out);
bool aml_hal_mmio_write(uint64_t addr, size_t width, uint64_t val);
bool aml_hal_io_read(uint16_t port, size_t width, uint64_t *out);
bool aml_hal_io_write(uint16_t port, size_t width, uint64_t val);
bool aml_hal_pci_read(uint16_t seg, uint8_t bus, uint8_t dev, uint8_t func, uint32_t offset, size_t width, uint64_t *out);
bool aml_hal_pci_write(uint16_t seg, uint8_t bus, uint8_t dev, uint8_t func, uint32_t offset, size_t width, uint64_t val);

#endif
