#include <kernel/acpi.h>
#include <kernel/acpi/hal.h>
#include <kernel/acpi/namespace.h>
#include <kernel/acpi/eval.h>

#include "internal/debug.h"

static bool aml_eval_pci_int(aml_node_t *scope, const char *name, uint64_t *out) {
	aml_node_t *child = aml_namespace_find_child(scope, name);
	if (!child) return false;

	if (child->object.type == AML_OBJ_TYPE_INTEGER) {
		*out = child->object.integer;
		return true;
	}else if (child->object.type == AML_OBJ_TYPE_METHOD){	
		aml_object_t res = {0};
		if(aml_eval_method(child, NULL, 0, &res)) {

			if(res.type != AML_OBJ_TYPE_INTEGER){
				aml_debug("aml_eval_pci_int: %s result is not a integer %d", res.name, res.type);
				return false;
			}

			*out = res.integer;
			aml_clean_object_contents(&res);
			return true;
		}

		aml_debug("aml_eval_pci_int: failed to evaluate method %s\n", child->name);
		return false;
	}	

	aml_debug("eval_pci_int: unsupported type %d for %s\n", child->object.type, name);
	return false;
}

static void aml_resolve_pci_address(aml_node_t *region_node, uint16_t *seg, uint8_t *bus, uint8_t *dev, uint8_t *func) {
	*seg = 0;
	*bus = 0;
	*dev = 0;
	*func = 0;

	bool has_adr = false;
	bool has_bbn = false;
	bool has_seg = false;

	aml_node_t *curr = region_node->parent;
	while (curr) {
		uint64_t val = 0;

		if (!has_adr && aml_eval_pci_int(curr, "_ADR", &val)) {
			*dev = (uint8_t)((val >> 16) & 0xFF);
			*func = (uint8_t)(val & 0xFF);
			has_adr = true;
		}
		if (!has_bbn && aml_eval_pci_int(curr, "_BBN", &val)) {
			*bus = (uint8_t)(val & 0xFF);
			has_bbn = true;
		}
		if (!has_seg && aml_eval_pci_int(curr, "_SEG", &val)) {
			*seg = (uint16_t)(val & 0xFFFF);
			has_seg = true;
		}

		if (has_adr && has_bbn && has_seg) break;
		curr = curr->parent;
	}
}

bool aml_region_write(aml_node_t *region_node, uint64_t offset, size_t width, uint64_t val) {
	aml_object_t *reg = &region_node->object;
	if (reg->type != AML_OBJ_TYPE_REGION) return false;

	if (reg->region.length > 0 && offset + width > reg->region.length) {
		aml_debug("region_write: Out of bounds (%s: offset=%#llx width=%zu len=%#llx)\n",
			region_node->name,
			(unsigned long long)offset,
			width,
			(unsigned long long)reg->region.length);
		return false;
	}

	uint64_t addr = reg->region.offset + offset;

	switch (reg->region.space_byte) {
		case ACPI_ADDRESS_SPACE_SYSTEM_MEMORY:
			return aml_hal_mmio_write(addr, width, val);

		case ACPI_ADDRESS_SPACE_SYSTEM_IO:
			return aml_hal_io_write((uint16_t)addr, width, val);

		case ACPI_ADDRESS_SPACE_PCI_CONFIG: {
			uint16_t seg = 0;
			uint8_t bus = 0, dev = 0, func = 0;
			aml_resolve_pci_address(region_node, &seg, &bus, &dev, &func);
			return aml_hal_pci_write(seg, bus, dev, func, (uint32_t)addr, width, val);
		}

		default:
			aml_debug("region_write: Unsupported address space %u (%s)\n",
				reg->region.space_byte, region_node->name);
			return false;
	}
}

bool aml_region_read(aml_node_t *region_node, uint64_t offset, size_t width, uint64_t *out) {
	aml_object_t *reg = &region_node->object;
	if (reg->type != AML_OBJ_TYPE_REGION) return false;

	if (reg->region.length > 0 && offset + width > reg->region.length) {
		aml_debug("region_read: Out of bounds (%s: offset=%#llx width=%zu len=%#llx)\n",
			region_node->name,
			(unsigned long long)offset,
			width,
			(unsigned long long)reg->region.length);
		return false;
	}

	uint64_t addr = reg->region.offset + offset;

	switch (reg->region.space_byte) {
		case ACPI_ADDRESS_SPACE_SYSTEM_MEMORY:
			return aml_hal_mmio_read(addr, width, out);

		case ACPI_ADDRESS_SPACE_SYSTEM_IO:
			return aml_hal_io_read((uint16_t)addr, width, out);

		case ACPI_ADDRESS_SPACE_PCI_CONFIG: {
			uint16_t seg = 0;
			uint8_t bus = 0, dev = 0, func = 0;
			aml_resolve_pci_address(region_node, &seg, &bus, &dev, &func);
			return aml_hal_pci_read(seg, bus, dev, func, (uint32_t)addr, width, out);
		}

		default:
			aml_debug("region_read: Unsupported address space %u (%s)\n",
				reg->region.space_byte, region_node->name);
			return false;
	}
}
