#include "../internal/interpreter.h"
#include "../internal/namespace.h"
#include "../internal/parser.h"
#include "../internal/opcodes.h"
#include "../internal/stream.h"
#include "../internal/debug.h"
#include "../internal/helpers.h"
#include "../internal/io.h"

static bool aml_eval_create_field(aml_exec_ctx_t *ctx, aml_stream_t *s, uint32_t bit_len) {
    aml_object_t *buf_obj = aml_resolve_target(ctx, s);
    if (!buf_obj || buf_obj->type != AML_OBJ_TYPE_BUFFER) {
        aml_debug("create_field: Failed to resolve buffer object\n");
        return false;
    }

    aml_object_t offset_obj = {0};
    if (!aml_eval_term(ctx, s, &offset_obj)) {
        aml_debug("create_field: Failed to eval offset object\n");
        return false;
    }

    uint64_t byte_offset;
    if (!aml_parse_obj_to_u64(&offset_obj, &byte_offset)){
        aml_debug("create_field: Failed to parse offset object to u64\n");
        return false;
    }

    char name[ACPI_NODE_NAME_MAX] = {0};
    if (!aml_parse_name_string(s, name, sizeof(name))) {
        aml_debug("create_field: Failed to parse name string\n");
        return false;
    }

    aml_node_t *field_node = aml_namespace_create_node(name);
    if (!field_node){
        aml_debug("create_field: Failed to create node %s\n", name);
        return false;
    }

    field_node->object.type = AML_OBJ_TYPE_BUFFER_FIELD;
    field_node->object.buffer_field.buffer_obj = buf_obj;
    field_node->object.buffer_field.bit_offset = (uint32_t)(byte_offset * 8);
    field_node->object.buffer_field.bit_length = bit_len;

    aml_namespace_insert_node(field_node, ctx->scope);
    if (!aml_ctx_track_node(ctx, field_node)) {
        aml_namespace_delete_node(field_node);
        return false;
    }

    return true;
}

static bool aml_store_buffer_field(aml_object_t *bf, const aml_object_t *val) {
    aml_object_t *buf_obj = bf->buffer_field.buffer_obj;
    if (!buf_obj || buf_obj->type != AML_OBJ_TYPE_BUFFER || !buf_obj->buffer.data) {
        aml_debug("store_buffer_field: Invalid target buffer\n");
        return false;
    }

    uint64_t raw_val = 0;
    if (!aml_parse_obj_to_u64(val, &raw_val)) {
        aml_debug("store_buffer_field: Failed to convert value to u64\n");
        return false;
    }

    uint32_t bit_offset = bf->buffer_field.bit_offset;
    uint32_t bit_length = bf->buffer_field.bit_length;

    if (bit_length == 0) {
        return true;
    }
    if (bit_length > 64) {
        aml_debug("store_buffer_field: Bit length > 64 not supported (%u)\n", bit_length);
        return false;
    }
    if ((uint64_t)bit_offset + bit_length > (uint64_t)buf_obj->buffer.length * 8) {
        aml_debug("store_buffer_field: Out of bounds (offset=%u len=%u buf=%zu)\n",
                  bit_offset, bit_length, buf_obj->buffer.length);
        return false;
    }

    uint8_t *data = buf_obj->buffer.data;
    for (uint32_t i = 0; i < bit_length; i++) {
        uint32_t pos = bit_offset + i;
        uint8_t mask = (uint8_t)(1U << (pos % 8));
        if ((raw_val >> i) & 1ULL) {
            data[pos / 8] |= mask;
        } else {
            data[pos / 8] &= (uint8_t)~mask;
        }
    }

    return true;
}

static bool aml_store_field(aml_object_t *obj, const aml_object_t *val) {
	if (!obj->field.region) {
		aml_debug("store_field: Field %s has NULL region\n", obj->name);
		return false;
	}

	uint64_t raw_val = 0;
	if (!aml_parse_obj_to_u64(val, &raw_val)) {
		aml_debug("store_field: Failed to convert value to u64 for %s\n", obj->name);
		return false;
	}

	uint32_t bit_offset = obj->field.bit_offset;
	uint32_t bit_length = obj->field.bit_length;

	if (bit_length == 0) {
		return true;
	}
	if (bit_length > 64) {
		aml_debug("store_field: Field %s bit_length > 64 (%u)\n", obj->name, bit_length);
		return false;
	}

	size_t width = field_access_width(obj->field.flags, bit_length);
	uint8_t update_rule = (obj->field.flags >> 5) & 0x03;

	uint64_t byte_offset = bit_offset / 8;
	uint64_t aligned_offset = byte_offset & ~(uint64_t)(width - 1);
	uint32_t bit_in_chunk = (uint32_t)((byte_offset - aligned_offset) * 8 + (bit_offset % 8));

	uint32_t bits_written = 0;

	while (bits_written < bit_length) {
		uint32_t avail = (uint32_t)(width * 8) - bit_in_chunk;
		uint32_t take = bit_length - bits_written;
		if (take > avail) take = avail;

		uint64_t mask = (take == 64) ? ~0ULL : ((1ULL << take) - 1ULL);
		uint64_t shifted_mask = mask << bit_in_chunk;
		uint64_t chunk = (raw_val >> bits_written) & mask;
		uint64_t unit_val = 0;

		if (take == width * 8) {
			unit_val = chunk;
		} else {
			if (update_rule == 0) {
				if (!aml_region_read(obj->field.region, aligned_offset, width, &unit_val)) {
					return false;
				}
				unit_val = (unit_val & ~shifted_mask) | (chunk << bit_in_chunk);
			} else if (update_rule == 1) {
				unit_val = (~shifted_mask) | (chunk << bit_in_chunk);
			} else {
				unit_val = chunk << bit_in_chunk;
			}
		}

		if (!aml_region_write(obj->field.region, aligned_offset, width, unit_val)) {
			return false;
		}

		bits_written += take;
		aligned_offset += width;
		bit_in_chunk = 0;
	}

	return true;
}

static bool aml_exec_store(aml_exec_ctx_t *ctx, aml_stream_t *s) {
    aml_object_t val = {0};
    if (!aml_eval_term(ctx, s, &val)) {
        aml_debug("store: Failed to eval source term\n");
        return false;
    }

    if (!aml_stream_has_bytes(s, 1)) return false;

    if (*s->curr == ZeroOp) {
        aml_stream_consume_u8(s, NULL);
        return true;
    }

    aml_object_t *target = aml_resolve_target(ctx, s);
    if (!target) {
        aml_debug("store: Failed to resolve target\n");
        return false;
    }

    if (target->type == AML_OBJ_TYPE_BUFFER_FIELD) {
        return aml_store_buffer_field(target, &val);
    }

    if (target->type == AML_OBJ_TYPE_FIELD) {
        return aml_store_field(target, &val);
    }

    aml_clean_object_contents(target);
    bool ret = aml_clone_object(&val, target);
    aml_clean_object_contents(&val);

    return ret;
}

static bool aml_exec_if(aml_exec_ctx_t *ctx, aml_stream_t *s) {
    const uint8_t *pkg_start = s->curr;
    uint32_t pkg_len = 0;

    if (!aml_parse_pkg_length(s, &pkg_len)) return false;

    const uint8_t *if_end = pkg_start + pkg_len;
    if (if_end > s->end) return false;

    aml_object_t cond = {0};
    if (!aml_eval_term(ctx, s, &cond)) return false;

    uint64_t cond_value = 0;
    if (!aml_parse_obj_to_u64(&cond, &cond_value)) return false;

    bool taken = (cond_value != 0);
    if (taken) {
        aml_stream_t sub = { .start = s->curr, .curr = s->curr, .end = if_end };
        if (!aml_exec_block(ctx, &sub)) return false;
    }
    s->curr = if_end;

    if (s->curr < s->end && *s->curr == ElseOp) {
        aml_stream_consume_u8(s, NULL);

        const uint8_t *else_pkg_start = s->curr;
        uint32_t else_len = 0;

        if (!aml_parse_pkg_length(s, &else_len)) return false;
        const uint8_t *else_end = else_pkg_start + else_len;
        if (else_end > s->end) return false;

        if (!taken) {
            aml_stream_t sub = { .start = s->curr, .curr = s->curr, .end = else_end };
            if (!aml_exec_block(ctx, &sub)) return false;
        }
        s->curr = else_end;
    }
    return true;
}

bool aml_exec_block(aml_exec_ctx_t *ctx, aml_stream_t *s) {
    aml_node_t *node = NULL;
    while (s->curr < s->end && !ctx->has_returned) {
        enum aml_opcode op = aml_stream_read_opcode(s);

        switch (op) {
            case AddOp:
            case SubtractOp:
            case ShiftLeftOp:
            case ShiftRightOp:
            case AndOp:
            case OrOp:
            case XorOp: {
                aml_object_t dummy = {0};
                if (!aml_eval_term(ctx, s, &dummy)) {
                    aml_debug("block: Failed to eval term\n");
                    return false;
                }
                break;
            }

            case StoreOp: {
                aml_stream_consume_opcode(s);
                if (!aml_exec_store(ctx, s)) {
                    aml_debug("block: Failed to exec store\n");
                    return false;
                }
                break;
            }

            case IfOp: {
                aml_stream_consume_opcode(s);
                if (!aml_exec_if(ctx, s)) {
                    aml_debug("block: Failed to exec if\n");
                    return false;
                }
                break;
            }

            case NameOp: {
                aml_stream_consume_opcode(s);
                if (!aml_namespace_parse_name(s, &node)) {
                    aml_debug("block: Failed to parse name\n");
                    return false;
                }

                aml_namespace_insert_node(node, ctx->scope);
                if (!aml_ctx_track_node(ctx, node)) {
                    aml_namespace_remove_node(node);
                    aml_debug("block: Failed to track node %s\n", node->name);
                    return false;
                }

                break;
            }

            case CreateByteFieldOp:
                aml_stream_consume_opcode(s);
                if (!aml_eval_create_field(ctx, s, 8)) {
                    aml_debug("block: Failed to create byte field\n");
                    return false;
                }
                break;
            case CreateWordFieldOp:
                aml_stream_consume_opcode(s);
                if (!aml_eval_create_field(ctx, s, 16)) {
                    aml_debug("block: Failed to create word field\n");
                    return false;
                }
                break;
            case CreateDWordFieldOp:
                aml_stream_consume_opcode(s);
                if (!aml_eval_create_field(ctx, s, 32)){
                    aml_debug("block: Failed to create dword field\n");
                    return false;
                }
                break;
            case CreateQWordFieldOp:
                aml_stream_consume_opcode(s);
                if (!aml_eval_create_field(ctx, s, 64)) {
                    aml_debug("block: Failed to create qword field\n");
                    return false;
                }
                break;

            case ReturnOp: {
                aml_stream_consume_opcode(s);
                if (!aml_eval_term(ctx, s, &ctx->return_value)) {
                    aml_debug("block: Failed to eval return value\n");
                    return false;
                }

                ctx->has_returned = true;
                return true;
            }

            default:
                aml_debug("block: Unknown opcode: %#02x (%s)\n", op, aml_opcode_to_string(op));
                return false;
        }
    }
    return true;
}