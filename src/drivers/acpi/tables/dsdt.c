#include <kernel/init.h>

#include "../internal.h"

void __init acpi_parse_dsdt(struct acpi_dsdt *dsdt) {
	const uint8_t *aml    = dsdt->definition_block;
	const size_t   length = dsdt->header.length - sizeof(struct acpi_sdt_header);

	acpi_load_namespace(aml, length);
}
