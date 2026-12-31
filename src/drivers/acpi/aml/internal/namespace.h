#ifndef __AML_INTERNAL_NAMESPACE_H
#define __AML_INTERNAL_NAMESPACE_H

#include <kernel/acpi/namespace.h>

extern aml_node_t *aml_namespace_root_node;

// nodes
aml_node_t *aml_namespace_create_node(const char *name);
bool aml_namespace_insert_node(aml_node_t *node, aml_node_t *parent);
void aml_namespace_remove_node(aml_node_t *node);
void aml_clean_object_contents(aml_object_t *obj);
void aml_namespace_delete_node(aml_node_t *node);

#endif