#include "internal/helpers.h"

bool aml_name_next_segment(const char **p, char *out, size_t out_size) {
	if (!p || !*p || **p == '\0') return false;

	size_t i = 0;
	while (**p != '\0' && **p != '.') {
		if (i + 1 < out_size) {
			out[i++] = **p;
		}
		(*p)++;
	}
	out[i] = '\0';

	if (**p == '.') {
		(*p)++;
	}
	return i > 0;
}
