#include "../internal/parser.h"
#include "../internal/stream.h"
#include "../internal/namespace.h"

bool aml_namespace_parse_method(aml_stream_t *s, aml_node_t **out_node) {
	const uint8_t *pkg_start = s->curr;
	uint32_t pkg_len;

	if (!aml_parse_pkg_length(s, &pkg_len)) return false;
	if (pkg_len == 0) return false;

	const uint8_t *method_end = pkg_start + pkg_len;
	if (method_end > s->end || method_end < s->curr) return false;

	char name[ACPI_NODE_NAME_MAX] = {0};
	if (!aml_parse_name_string(s, name, ACPI_NODE_NAME_MAX)) return false;

	uint8_t flags;
	if (!aml_stream_consume_u8(s, &flags)) return false;
	if (s->curr > method_end) return false;

	if(out_node){
		aml_node_t *node = aml_namespace_create_node(name);
		if (!node) return false;

		node->object.type = AML_OBJ_TYPE_METHOD;
		node->object.method.arg_count = flags & 0x07;
		node->object.method.aml_start = s->curr;
		node->object.method.aml_length = method_end - s->curr;
		*out_node = node;
	}

	s->curr = method_end;
	return true;
}
