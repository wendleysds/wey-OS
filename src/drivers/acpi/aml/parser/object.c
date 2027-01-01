#include <kernel/acpi.h>
#include <kernel/acpi/hal.h>
#include <lib/string.h>
#include <mm/kheap.h>

#include "../internal/helpers.h"
#include "../internal/stream.h"
#include "../internal/namespace.h"
#include "../internal/parser.h"
#include "../internal/debug.h"
#include "../internal/io.h"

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

		case AML_OBJ_TYPE_BUFFER_FIELD: {
            if (!obj->buffer_field.buffer_obj ||
                obj->buffer_field.buffer_obj->type != AML_OBJ_TYPE_BUFFER) {
                return 0;
            }
            uint8_t *data = obj->buffer_field.buffer_obj->buffer.data;
            uint32_t byte_off = obj->buffer_field.bit_offset / 8;
            uint32_t byte_len = obj->buffer_field.bit_length / 8;
            uint32_t max_len  = obj->buffer_field.buffer_obj->buffer.length;
            if (byte_off + byte_len > max_len) return 0;

            uint64_t val = 0;
            for (uint32_t i = 0; i < byte_len; i++) {
                val |= ((uint64_t)data[byte_off + i]) << (i * 8);
            }
            *out_val = val;
			return true;
        }

		case AML_OBJ_TYPE_FIELD:
			return aml_read_field(obj, out_val);

        default:
			aml_debug("Object type not supported: %d\n", obj->type);
            return false;
    }
}

bool aml_clone_object(const aml_object_t *src, aml_object_t *dst) {
    if (!src || !dst) return false;
    *dst = *src;

	INIT_LIST_HEAD(&dst->node);
    switch (src->type) {
        case AML_OBJ_TYPE_BUFFER:
            if (src->buffer.length > 0 && src->buffer.data) {
                uint8_t *copy = (uint8_t *)kmalloc(src->buffer.length);
                if (!copy) {
                    dst->buffer.data = NULL;
                    dst->buffer.length = 0;
                    return false;
                }
                memcpy(copy, src->buffer.data, src->buffer.length);
                dst->buffer.data = copy;
            } else {
                dst->buffer.data = NULL;
                dst->buffer.length = 0;
            }
            return true;

        case AML_OBJ_TYPE_STRING:
            if (src->string) {
                size_t len = strlen(src->string);
                char *copy = (char *)kmalloc(len + 1);
                if (!copy) {
                    dst->string = NULL;
                    return false;
                }
                memcpy(copy, src->string, len + 1);
                dst->string = copy;
            }
            return true;

        case AML_OBJ_TYPE_PACKAGE: {
            INIT_LIST_HEAD(&dst->package.list);
            dst->package.count = 0;

            aml_object_t *elem;
            list_for_each_entry(elem, &src->package.list, node) {
                aml_object_t *copy = (aml_object_t *)kmalloc(sizeof(*copy));
                if (!copy) {
                    aml_clean_object_contents(dst);
                    return false;
                }
                if (!aml_clone_object(elem, copy)) {
                    kfree(copy);
                    aml_clean_object_contents(dst);
                    return false;
                }
                INIT_LIST_HEAD(&copy->node);
                list_add_tail(&copy->node, &dst->package.list);
                dst->package.count++;
            }
            return true;
        }

        default:
            return true;
    }
}
