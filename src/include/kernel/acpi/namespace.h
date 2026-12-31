#ifndef _ACPI_NAMESPACE_H
#define _ACPI_NAMESPACE_H

#include <kernel/acpi/types.h>

typedef void (*visitor_fn_t)(aml_node_t*);

int acpi_load_namespace(const uint8_t *aml, size_t length);
void acpi_unload_namespace(void);

aml_node_t *aml_namespace_find_child(aml_node_t *parent, const char *segment);
aml_node_t *aml_namespace_lookup(aml_node_t *scope, const char *path);
void acpi_namespace_walk(visitor_fn_t visitor);

#endif