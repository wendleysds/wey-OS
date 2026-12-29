#include <kernel/printk.h>
#include <lib/string.h>
#include <mm/kheap.h>

#include "../internal/stream.h"
#include "../internal/parser.h"
#include "../internal/debug.h"
#include "../internal/namespace.h"
#include "../internal/helpers.h"

bool aml_name_next_segment(const char **p, char *out, size_t out_size);

static bool aml_skip_package(aml_stream_t *s) {
	const uint8_t *pkg_start = s->curr;
	uint32_t pkg_len;
	if (!aml_parse_pkg_length(s, &pkg_len)) return false;

	const uint8_t *pkg_end = pkg_start + pkg_len;
	if (pkg_end > s->end) return false;

	s->curr = pkg_end;
	return true;
}

static aml_node_t *aml_namespace_get_or_create(aml_node_t *scope, const char *path) {
	if (!path || path[0] == '\0' || !aml_namespace_root_node) {
		return NULL;
	}

	const char *p = path;
	aml_node_t *curr = scope ? scope : aml_namespace_root_node;

	if (*p == '\\') {
		curr = aml_namespace_root_node;
		p++;
		if (*p == '\0') return aml_namespace_root_node;
	} else if (*p == '^') {
		while (*p == '^') {
			curr = curr->parent ? curr->parent : aml_namespace_root_node;
			p++;
		}
	}

	char seg[ACPI_NODE_NAME_MAX];
	while (aml_name_next_segment(&p, seg, sizeof(seg))) {
		aml_node_t *next = aml_namespace_find_child(curr, seg);
		if (!next) {
			next = aml_namespace_create_node(seg);
			if (!next) return NULL;
			next->object.type = AML_OBJ_TYPE_SCOPE;
			aml_namespace_insert_node(next, curr);
		}
		curr = next;
	}

	return curr;
}

static bool aml_parse_alias(aml_stream_t *s, aml_node_t *scope) {
    char source_path[ACPI_NODE_NAME_MAX] = {0};
    char alias_path[ACPI_NODE_NAME_MAX] = {0};

    if (!aml_parse_name_string(s, source_path, sizeof(source_path))) {
        return false;
    }
    if (!aml_parse_name_string(s, alias_path, sizeof(alias_path))) {
        return false;
    }

    aml_node_t *target = aml_namespace_lookup(scope, source_path);
    if (!target) {
        aml_debug("alias: target not found: %s -> %s\n",
			source_path,
			alias_path
		);
        return false;
    }

    aml_node_t *alias_node = aml_namespace_get_or_create(scope, alias_path);
    if (!alias_node) {
        return false;
    }

    alias_node->object.type = AML_OBJ_TYPE_ALIAS;
    alias_node->object.alias.target = target;
    return true;
}

int aml_namespace_parse_scope(aml_node_t *scope, const uint8_t *aml, size_t length) {
	aml_stream_t stream = { .curr = aml, .end = aml + length, .start = aml };
	aml_stream_t *s = &stream;
	aml_node_t *node = NULL;


	while (s->curr < s->end) {
		enum aml_opcode opcode = aml_stream_consume_opcode(s);
		bool result = false;
		node = NULL;

		switch (opcode) {
			case DeviceOpList: 
				result = aml_namespace_parse_device(scope, s); 
				break;
			case MethodOp: 
				result = aml_namespace_parse_method(s, &node); 
				if(node && result) {
					aml_namespace_insert_node(node, scope);
				}
				break;
			case ScopeOp: {
				const uint8_t *pkg_start = s->curr;
				uint32_t pkg_len;
				if (!aml_parse_pkg_length(s, &pkg_len)) {
					result = false;
					break;
				}

				const uint8_t *scope_end = pkg_start + pkg_len;
				if (scope_end > s->end) {
					result = false;
					break;
				}

				char path[128] = {0};
				if (!aml_parse_name_string(s, path, sizeof(path))) {
					result = false;
					break;
				}

				aml_node_t *target = aml_namespace_lookup(scope, path);
				if (!target) {
					target = aml_namespace_get_or_create(scope, path);
				}
				if (!target) {
					result = false;
					break;
				}

				if (s->curr < scope_end) {
					aml_namespace_parse_scope(target, s->curr, scope_end - s->curr);
				}

				s->curr = scope_end;
				result = true;
				break;
			}
			case NameOp: 
				result = aml_namespace_parse_name(s, &node); 
				if(node && result) {
					aml_namespace_insert_node(node, scope);
				}
				break;
			case OpRegionOp: 
				result = aml_namespace_parse_region(s, &node);
				if(node && result) {
					aml_namespace_insert_node(node, scope);
				}
				break;
			case MutexOp: {
					result = aml_parse_name_string(s, NULL, 0);
					if (!result) break;
					result = aml_stream_consume_u8(s, NULL);
				}
				break;
			case AliasOp:
				result = aml_parse_alias(s, scope); 
				break;
			case FieldOp: {
				aml_node_t *fields = NULL;
				result = aml_namespace_parse_field(s, scope, &fields);
				while (fields && result) {
					aml_node_t *next = fields->peer;
					fields->peer = NULL;
					aml_namespace_insert_node(fields, scope);
					fields = next;
				}
			}
			break;

			default:
				switch (opcode) {
					case ThermalZoneOpList:
					case BankFieldOp:
					case IndexFieldOp:
					case ProcessorOp:
					case PowerResOp:
					case IfOp:
					case ElseOp:
					case WhileOp:
					case BufferOp:
					case PackageOp:
					case VarPackageOp:
						if (!aml_skip_package(s)) return -1;
						result = true;
						break;
					default:
						aml_debug("scope: Unknown opcode: %#02x (%s)\n", opcode, aml_opcode_to_string(opcode));
						return 1;
				}
				break;
		}

		if (!result){
			aml_debug("scope: Failed to parse opcode: %#02x (%s)\n", opcode, aml_opcode_to_string(opcode));
			return 1;
		}
	}

	return 0;
}