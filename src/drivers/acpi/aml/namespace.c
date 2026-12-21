#include <kernel/acpi.h>
#include <kernel/printk.h>
#include <lib/string.h>
#include <mm/kheap.h>

#include "internal/parser.h"
#include "internal/namespace.h"

static void acpi_namespace_walk_recursive(aml_node_t *node, visitor_fn_t visitor){
	if(!node) return;

	visitor(node);

	acpi_namespace_walk_recursive(node->peer, visitor);
	acpi_namespace_walk_recursive(node->child, visitor);
}

void acpi_namespace_walk(visitor_fn_t visitor){
	acpi_namespace_walk_recursive(aml_namespace_root_node, visitor);
}

int acpi_load_namespace(const uint8_t *aml, size_t length) {
    aml_namespace_root_node = aml_namespace_create_node("\\");
    if (!aml_namespace_root_node) return 1;

    int ret = aml_namespace_parse_scope(aml_namespace_root_node, aml, length);
    if (ret < 0) {
        return ret;
    }

    return 0;
}

void acpi_unload_namespace(void) {
	aml_namespace_delete_node(aml_namespace_root_node);
	aml_namespace_root_node = NULL;
}

