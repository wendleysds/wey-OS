#ifndef _ACPI_EVAL_H
#define _ACPI_EVAL_H

#include <kernel/acpi/types.h>

bool aml_eval_method(aml_node_t *method_node, aml_object_t *args, uint8_t arg_count, aml_object_t *out_result);
void aml_clean_object_contents(aml_object_t *obj);

#endif /* _ACPI_EVAL_H */