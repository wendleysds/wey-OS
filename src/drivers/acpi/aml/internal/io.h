#ifndef __AML_INTERNAL_IO_H
#define __AML_INTERNAL_IO_H

#include <kernel/acpi/types.h>

bool aml_region_write(aml_node_t *region_node, uint64_t offset, size_t width, uint64_t val);
bool aml_region_read(aml_node_t *region_node, uint64_t offset, size_t width, uint64_t *out);

#endif /* __AML_INTERNAL_IO_H */