#include "../internal/parser.h"
#include "../internal/namespace.h"

bool aml_namespace_parse_name(aml_stream_t *s, aml_node_t **out_node) {
	char name[ACPI_NODE_NAME_MAX] = {0};

	if (!aml_parse_name_string(s, name, ACPI_NODE_NAME_MAX)) {
	    return false;
	}

	if(out_node){
		aml_node_t *node = aml_namespace_create_node(name);
		if (!node) return false;

		if (!aml_parse_object(s, &node->object)) {
			aml_namespace_delete_node(node);
			return false;
		}

		*out_node = node;
	}else{
		aml_object_t dummy = {0};
		if (!aml_parse_object(s, &dummy)) {
			return false;
		}
		aml_clean_object_contents(&dummy);
	}

	return true;
}
