#include <kernel/acpi.h>
#include <kernel/acpi/hal.h>
#include <lib/string.h>
#include <mm/kheap.h>

#include "../internal/stream.h"
#include "../internal/parser.h"
#include "../internal/namespace.h"
#include "../internal/debug.h"
#include "../internal/interpreter.h"

bool aml_parse_object(aml_stream_t *s, aml_object_t *obj) {
	enum aml_opcode op = aml_stream_read_opcode(s);

	if (opcode_is_digit(op)) {
		uint64_t value;
		if (!aml_parse_integer(s, &value)) return false;
		obj->type = AML_OBJ_TYPE_INTEGER;
		obj->integer = value;
		return true;
	} else if (op == StringPrefix) {
		aml_stream_consume_opcode(s); 
		const uint8_t *tmp = s->curr;
		while (s->curr < s->end && *s->curr != '\0') s->curr++;
		if (s->curr >= s->end) return false;

		size_t str_size = s->curr - tmp;
		char *str = (char *)kmalloc(str_size + 1);
		if (!str) return false;

		memcpy(str, tmp, str_size);
		str[str_size] = '\0';
		
		s->curr++;
		obj->type = AML_OBJ_TYPE_STRING;
		obj->string = str;
		return true;
	} else if (op == BufferOp || op == PackageOp || op == VarPackageOp) {
		aml_stream_consume_opcode(s); 

		const uint8_t *pkg_start = s->curr;
		uint32_t pkg_len;
		if (!aml_parse_pkg_length(s, &pkg_len)) return false;

		const uint8_t *pkg_end = pkg_start + pkg_len;
		if (pkg_end > s->end) return false;

		if (op == BufferOp) {
			uint64_t buf_size = 0;

			// TODO: Eval term arg
			if (!aml_parse_integer(s, &buf_size)) return false;

			size_t init_len = (size_t)(pkg_end - s->curr);

			size_t copy_len = (init_len < buf_size) ? init_len : (size_t)buf_size;

			uint8_t *buff = kzalloc(buf_size);
			if (!buff && buf_size > 0) return false;

			if (copy_len > 0) {
				memcpy(buff, s->curr, copy_len);
			}

			obj->type = AML_OBJ_TYPE_BUFFER;
			obj->buffer.data = buff;
			obj->buffer.length = buf_size;
			s->curr = pkg_end;
			return true;
		} else {
			obj->type = AML_OBJ_TYPE_PACKAGE;
			
			if (op == PackageOp) {
				aml_stream_consume_u8(s, NULL);
			} else { // VarPackageOp
				aml_parse_integer(s, NULL);
			}

			INIT_LIST_HEAD(&obj->package.list);
			obj->package.count = 0;

			while (s->curr < pkg_end) {
				aml_object_t *elem = kzalloc(sizeof(aml_object_t));
				if(!elem) break;
				
				INIT_LIST_HEAD(&elem->node);
				
				if (!aml_parse_object(s, elem)) {
					kfree(elem);
					break; 
				}

				list_add_tail(&elem->node, &obj->package.list);
				obj->package.count++;
			}

			s->curr = pkg_end; 
			return true;
		}
	} else if (opcode_is_char(op)) {
		char ref_name[ACPI_NODE_NAME_MAX] = {0};
		if (!aml_parse_name_string(s, ref_name, ACPI_NODE_NAME_MAX)) return false;
		
		obj->type = AML_OBJ_TYPE_STRING; 
		char *str = (char *)kmalloc(strlen(ref_name) + 1);
		if (str) {
			strcpy(str, ref_name);
			obj->string = str;
		}
		return true;
	}
	
	return false; 
}

static size_t field_access_width(uint8_t flags, uint32_t bit_length) {
	switch (flags & 0x0F) {
		case ACPI_ACCESS_SIZE_BYTE:  return 1;
		case ACPI_ACCESS_SIZE_WORD:  return 2;
		case ACPI_ACCESS_SIZE_DWORD: return 4;
		case ACPI_ACCESS_SIZE_QWORD: return 8;
		case ACPI_ACCESS_SIZE_ANY:
		default:
			if (bit_length <= 8)  return 1;
			if (bit_length <= 16) return 2;
			if (bit_length <= 32) return 4;
			return 8;
	}
}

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

static bool aml_region_read(aml_node_t *region_node, uint64_t offset, size_t width, uint64_t *out) {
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

static bool aml_read_field(const aml_object_t *obj, uint64_t *out_val) {
	if (!obj->field.region) {
		aml_debug("read_field: Field %s has NULL region\n", obj->name);
		return false;
	}

	uint32_t bit_offset = obj->field.bit_offset;
	uint32_t bit_length = obj->field.bit_length;

	if (bit_length == 0) {
		*out_val = 0;
		return true;
	}
	if (bit_length > 64) {
		aml_debug("read_field: Field %s bit_length > 64 (%u)\n", obj->name, bit_length);
		return false;
	}

	size_t width = field_access_width(obj->field.flags, bit_length);
	uint64_t byte_offset = bit_offset / 8;
	uint64_t aligned_offset = byte_offset & ~(uint64_t)(width - 1);
	uint32_t bit_in_chunk = (uint32_t)((byte_offset - aligned_offset) * 8 + (bit_offset % 8));

	uint64_t result = 0;
	uint32_t bits_read = 0;

	while (bits_read < bit_length) {
		uint64_t raw = 0;
		if (!aml_region_read(obj->field.region, aligned_offset, width, &raw)) {
			return false;
		}

		uint32_t avail = (uint32_t)(width * 8) - bit_in_chunk;
		uint32_t take = bit_length - bits_read;
		if (take > avail) take = avail;

		uint64_t chunk = raw >> bit_in_chunk;
		if (take < 64) {
			chunk &= (1ULL << take) - 1;
		}

		result |= (chunk << bits_read);
		bits_read += take;
		aligned_offset += width;
		bit_in_chunk = 0;
	}

	*out_val = result;
	return true;
}

bool aml_parse_obj_to_u64(const aml_object_t *obj, uint64_t *out_val){
	if (!obj || !out_val) return false;

    switch (obj->type) {
        case AML_OBJ_TYPE_INTEGER:
            *out_val = obj->integer;
			return true;

		case AML_OBJ_TYPE_FIELD:
			return aml_read_field(obj, out_val);

        default:
			aml_debug("Object type not supported: %d\n", obj->type);
            return false;
    }
}