#include <kernel/acpi.h>
#include "internal/helpers.h"
#include "internal/namespace.h"

bool aml_name_next_segment(const char **p, char *out, size_t out_size) {
	if (!p || !*p || **p == '\0') return false;

	size_t i = 0;
	while (**p != '\0' && **p != '.') {
		if (i + 1 < out_size) {
			out[i++] = **p;
		}
		(*p)++;
	}
	out[i] = '\0';

	if (**p == '.') {
		(*p)++;
	}
	return i > 0;
}

aml_node_t *aml_namespace_get_or_create(aml_node_t *scope, const char *path) {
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

size_t field_access_width(uint8_t flags, uint32_t bit_length) {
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