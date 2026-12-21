#include "../internal/parser.h"
#include "../internal/namespace.h"

bool aml_namespace_parse_name(aml_node_t *scope, aml_stream_t *s) {
	char name[ACPI_NODE_NAME_MAX] = {0};

	if (!aml_parse_name_string(s, name, ACPI_NODE_NAME_MAX)) {
	    return false;
	}

	aml_node_t *node = aml_namespace_create_node(name);
	if (!node) return false;

	if (!aml_parse_object(s, &node->object)) {
		goto out_clean;
	}

	aml_namespace_insert_node(node, scope);
	return true;

out_clean:
	if (node) aml_namespace_delete_node(node);
	return false;
}
