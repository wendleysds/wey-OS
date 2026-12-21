#ifndef __AML_INTERNAL_NAMESPACE_H
#define __AML_INTERNAL_NAMESPACE_H

#include "types.h"


extern aml_node_t *aml_namespace_root_node;

// nodes

typedef void (*aml_node_visitor_t)(aml_node_t*);

aml_node_t *aml_namespace_create_node(const char *name);
void aml_namespace_insert_node(aml_node_t *node, aml_node_t *parent);
void aml_namespace_remove_node(aml_node_t *node);
void aml_clean_object_contents(aml_object_t *obj);
void aml_namespace_delete_node(aml_node_t *node);

aml_node_t *aml_namespace_find_child(aml_node_t *parent, const char *segment);
aml_node_t *aml_namespace_lookup(aml_node_t *scope, const char *path);
void aml_namespace_walk(aml_node_visitor_t visitor);


#endif