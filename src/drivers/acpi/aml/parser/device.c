#include "../internal/parser.h"
#include "../internal/namespace.h"

bool aml_namespace_parse_device(aml_node_t *scope, aml_stream_t *s) {
	const uint8_t *pkg_start = s->curr;
	uint32_t pkg_len;
	if (!aml_parse_pkg_length(s, &pkg_len)) return false;
	if (pkg_len == 0) return true;

	const uint8_t *pkg_end = pkg_start + pkg_len;
	if (pkg_end > s->end) return false;

	char name[ACPI_NODE_NAME_MAX] = {0};
	if (!aml_parse_name_string(s, name, ACPI_NODE_NAME_MAX)) return false;

	aml_node_t *node = aml_namespace_create_node(name);
	if (!node) return false;

	node->object.type = AML_OBJ_TYPE_DEVICE;

	aml_namespace_insert_node(node, scope);

	if (s->curr < pkg_end) {
		aml_namespace_parse_scope(node, s->curr, pkg_end - s->curr);
	}

	s->curr = pkg_end;
	return true;
}