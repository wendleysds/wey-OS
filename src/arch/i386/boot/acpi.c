#include <def/compile.h>
#include <io/ports.h>
#include <stdbool.h>

#include "boot.h"

#define EBDA_PTR_ADDR      0x40E
#define CONV_MEM_TOP       0xA0000U
#define EBDA_MAX_SCAN_SIZE 0x0400U
#define BIOS_ROM_START     0xE0000U
#define BIOS_ROM_END       0x100000U
#define RSDP_ALIGN         16U
#define RSDP_MAX_V2_LEN    4096U

struct rsdp_descriptor_v1 {
	char     signature[8];
	uint8_t  checksum;
	char     oemid[6];
	uint8_t  revision;
	uint32_t rsdt_address;
} __packed;

struct rsdp_descriptor_v2 {
	struct rsdp_descriptor_v1 v1;
	uint32_t length;
	uint64_t xsdt_address;
	uint8_t  extended_checksum;
	uint8_t  reserved[3];
} __packed;

typedef union {
	struct rsdp_descriptor_v1 v1;
	struct rsdp_descriptor_v2 v2;
} rsdp_descriptor_t;

static inline uint8_t acpi_checksum_fs(uint32_t addr, size_t size) {
	uint8_t sum = 0;
	for (size_t i = 0; i < size; i++) {
		sum += rdfs8(addr + (uint32_t)i);
	}

	return sum;
}

static bool acpi_validate_rsdp_fs(uint32_t addr) {
	if ((addr % RSDP_ALIGN) != 0)
		return false;

	if (memcmp_fs(addr, "RSD PTR ", 8) != 0)
		return false;

	if (acpi_checksum_fs(addr, sizeof(struct rsdp_descriptor_v1)) != 0)
		return false;

	uint8_t revision = rdfs8(addr + offsetof(struct rsdp_descriptor_v1, revision));
	if (revision < 2)
		return true;

	uint32_t length = rdfs32(addr + offsetof(struct rsdp_descriptor_v2, length));
	if (length < sizeof(struct rsdp_descriptor_v2) || length > RSDP_MAX_V2_LEN)
		return false;

	if (addr >= BIOS_ROM_START && addr < BIOS_ROM_END) {
		if ((uint64_t)addr + length > BIOS_ROM_END)
			return false;
	}

	if (acpi_checksum_fs(addr, length) != 0)
		return false;

	return true;
}

static uint32_t acpi_scan_range(uint32_t start, uint32_t end) {
	if (start >= end)
		return 0;

	uint32_t rem = start % RSDP_ALIGN;
	uint32_t addr = (rem == 0) ? start : (start + (RSDP_ALIGN - rem));

	while (addr <= end - RSDP_ALIGN) {
		if (acpi_validate_rsdp_fs(addr))
			return addr;

		if (addr > UINT32_MAX - RSDP_ALIGN)
			break;

		addr += RSDP_ALIGN;
	}

	return 0;
}

int acpi_find_rsdp(struct boot_tag_acpi *acpi) {
	if (!acpi)
		return 0;

	set_fs(0x0000);

	uint32_t found_addr = 0;

	uint16_t ebda_seg = rdfs16(EBDA_PTR_ADDR);
	if (ebda_seg != 0) {
		uint32_t ebda_base = (uint32_t)ebda_seg * 16U;
		if (ebda_base < CONV_MEM_TOP) {
			uint32_t ebda_end = ebda_base + EBDA_MAX_SCAN_SIZE;
			if (ebda_end > CONV_MEM_TOP)
				ebda_end = CONV_MEM_TOP;

			found_addr = acpi_scan_range(ebda_base, ebda_end);
		}
	}

	if (found_addr == 0) {
		found_addr = acpi_scan_range(BIOS_ROM_START, BIOS_ROM_END);
	}

	if (found_addr == 0) {
		printf("RSDP not found\n");
		acpi->rsdp = 0;
		return 0;
	}

	printf("RSDP found at 0x%x\n", found_addr);
	acpi->rsdp = (uint64_t)found_addr;
	return 1;
}