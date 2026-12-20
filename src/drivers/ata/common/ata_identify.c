#include <lib/string.h>
#include "../internal.h"

static void ata_copy_string(char *dst, const uint16_t *words, size_t word_count){
	const size_t len = word_count * 2;
	for (size_t i = 0; i < word_count; i++) {
		const uint16_t w = words[i];
		dst[i * 2]     = (char)(w >> 8);
		dst[i * 2 + 1] = (char)(w & 0xFF);
	}
	dst[len] = '\0';

	for (size_t i = len; i > 0; i--) {
		if (dst[i - 1] != ' ' && dst[i - 1] != '\0') {
			break;
		}
		dst[i - 1] = '\0';
	}
}

void ata_parse_identify(struct ata_device_info *info, const uint16_t *id_buf){
	memset(info, 0, sizeof(*info));

	info->dma   = (id_buf[49] & (1 << 8)) != 0;
	info->lba48 = (id_buf[83] & (1 << 10)) != 0;

	if (id_buf[76] != 0xFFFF && (id_buf[76] & (1 << 8))) {
		info->ncq = true;
		info->ncq_depth = (uint8_t)((id_buf[75] & 0x1F) + 1);
	}

	if (info->lba48) {
		info->sectors =
			((uint64_t)id_buf[100]) |
			((uint64_t)id_buf[101] << 16) |
			((uint64_t)id_buf[102] << 32) |
			((uint64_t)id_buf[103] << 48);
	} else {
		info->sectors =
			((uint32_t)id_buf[60]) |
			((uint32_t)id_buf[61] << 16);
	}

	info->sec_size = ATA_SECTOR_SIZE;
	if ((id_buf[106] & (1 << 14)) && !(id_buf[106] & (1 << 15)) &&
	    (id_buf[106] & (1 << 12))) {
		uint32_t logical = ((uint32_t)id_buf[118] << 16) | id_buf[117];
		if (logical >= ATA_SECTOR_SIZE) {
			info->sec_size = logical;
		}
	}

	ata_copy_string(info->serial,   &id_buf[10], 10);
	ata_copy_string(info->firmware, &id_buf[23], 4);
	ata_copy_string(info->model,    &id_buf[27], 20);
}
