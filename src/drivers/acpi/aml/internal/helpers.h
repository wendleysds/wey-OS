#ifndef __AML_INTERNAL_HELPERS_H
#define __AML_INTERNAL_HELPERS_H

#include <kernel/acpi/namespace.h>

bool aml_name_next_segment(const char **p, char *out, size_t out_size);
aml_node_t *aml_namespace_get_or_create(aml_node_t *scope, const char *path);
size_t field_access_width(uint8_t flags, uint32_t bit_length);

#endif /* __AML_INTERNAL_HELPERS_H */