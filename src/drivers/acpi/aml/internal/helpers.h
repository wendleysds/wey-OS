#ifndef __AML_INTERNAL_HELPERS_H__
#define __AML_INTERNAL_HELPERS_H__

#include <stdbool.h>
#include <stddef.h>

bool aml_name_next_segment(const char **p, char *out, size_t out_size);

#endif /* __AML_INTERNAL_HELPERS_H__ */