#include <kernel/printk.h>
#include <device/blkdev.h>
#include <lib/string.h>
#include <lib/div64.h>
#include <mm/kheap.h>
#include <def/errno.h>

#include "internal.h"

static uint32_t gpt_crc32(const void *data, size_t len) {
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFF;

    for (size_t i = 0; i < len; i++) {
        crc ^= bytes[i];
        for (int j = 0; j < 8; j++) {
            if (crc & 1) {
                crc = (crc >> 1) ^ 0xEDB88320;
            } else {
                crc >>= 1;
            }
        }
    }
    return ~crc;
}

static bool is_guid_empty(const uint8_t guid[16]) {
    for (int i = 0; i < 16; i++) {
        if (guid[i] != 0) return false;
    }
    return true;
}
static int validate_gpt_header(
    const struct gpt_header *hdr,
    uint64_t expected_lba,
    uint64_t disk_sectors,
    uint32_t sec_size
){
    uint64_t array_bytes;
    sector_t array_sectors;
    sector_t array_end;

    uint8_t *tmp;
    uint32_t crc;

    if (!hdr || disk_sectors < 2 || sec_size == 0)
        return -EINVAL;

    if (memcmp((void*)hdr->signature, GPT_HEADER_SIGNATURE, GPT_HEADER_SIGNATURE_SZ) != 0)
        return -EINVAL;

    if (hdr->headerSize < sizeof(struct gpt_header) ||
        hdr->headerSize > sec_size)
        return -EINVAL;

    if (hdr->reserved != 0)
        return -EINVAL;

    if (hdr->currentLBA != expected_lba ||
        hdr->currentLBA >= disk_sectors)
        return -EINVAL;

    if (hdr->backupLBA >= disk_sectors ||
        hdr->backupLBA == hdr->currentLBA)
        return -EINVAL;

    if (hdr->firstUsableLBA > hdr->lastUsableLBA)
        return -EINVAL;

    if (hdr->lastUsableLBA >= disk_sectors)
        return -EINVAL;

    if (hdr->currentLBA >= hdr->firstUsableLBA &&
        hdr->currentLBA <= hdr->lastUsableLBA)
        return -EINVAL;

    if (hdr->backupLBA >= hdr->firstUsableLBA &&
        hdr->backupLBA <= hdr->lastUsableLBA)
        return -EINVAL;

    if (hdr->numPartEntries == 0 ||
        hdr->numPartEntries > 4096)
        return -EINVAL;

    if (hdr->partEntrySize < 128 ||
        hdr->partEntrySize % 8 != 0)
        return -EINVAL;

    array_bytes =
        (uint64_t)hdr->numPartEntries * hdr->partEntrySize;

    array_sectors = array_bytes;
    {
        sector_t rem = do_div(array_sectors, sec_size);
        array_sectors += !!rem;
    }

    if (hdr->partEntryStartingLBA >= disk_sectors)
        return -EINVAL;

    if (array_sectors > disk_sectors - hdr->partEntryStartingLBA)
        return -EINVAL;

    array_end = hdr->partEntryStartingLBA + array_sectors;

    if (hdr->partEntryStartingLBA <= hdr->lastUsableLBA &&
        array_end > hdr->firstUsableLBA)
        return -EINVAL;

    tmp = kmalloc(hdr->headerSize);
    if (!tmp)
        return -ENOMEM;

    memcpy(tmp, hdr, hdr->headerSize);

    ((struct gpt_header *)tmp)->headerCRC32 = 0;

    crc = gpt_crc32(tmp, hdr->headerSize);

    kfree(tmp);

    if (crc != hdr->headerCRC32)
        return -EINVAL;

    return 0;
}

int __parse_gpt_partitions(struct gendisk *disk, uint8_t *sec1){
    const struct gpt_header *header;
    uint8_t *part_entries = NULL;

    uint64_t disk_sectors;
    uint64_t array_bytes;
    uint64_t nr_sectors;

    int res;

    if (!disk || !sec1)
        return -EINVAL;

    if (disk->sec_size == 0)
        return -EINVAL;

    disk_sectors = disk->capacity;

    if (disk_sectors < 2)
        return -EINVAL;

    header = (const struct gpt_header *)sec1;

    res = validate_gpt_header(
        header,
        GPT_HEADER_LBA,
        disk_sectors,
        disk->sec_size
    );

    if (res < 0) {
        pr_err("BLK: %s: invalid GPT header (%d)\n",
            disk->name, res);
        return res;
    }

    array_bytes =
        (uint64_t)header->numPartEntries *
        header->partEntrySize;

    nr_sectors = array_bytes;
    {
        sector_t rem = do_div(nr_sectors, disk->sec_size);
        nr_sectors += !!rem;
    }

    if (nr_sectors > SIZE_MAX / disk->sec_size)
        return -EINVAL;

    part_entries = kzalloc((size_t)(nr_sectors * disk->sec_size));

    if (!part_entries)
        return -ENOMEM;

    res = __block_read(
        disk->bdev,
        header->partEntryStartingLBA,
        nr_sectors,
        part_entries
    );

    if (res < 0) {
        pr_err("BLK: %s: failed to read GPT partition array (%d)\n",
            disk->name, res);
        goto out;
    }

    uint32_t array_crc = gpt_crc32(
        part_entries,
        (size_t)array_bytes
    );

    if (array_crc != header->partEntryArrayCRC32) {
        pr_err(
            "BLK: %s: GPT partition array CRC mismatch "
            "(expected 0x%08x, got 0x%08x)\n",
            disk->name,
            header->partEntryArrayCRC32,
            array_crc
        );

        res = -EINVAL;
        goto out;
    }

    for (uint32_t i = 0; i < header->numPartEntries; i++) {
        const uint8_t *entry = GPT_PART_ENTRY(
            part_entries,
            header->partEntrySize,
            i
        );

        const struct gpt_partition *part =
            (const struct gpt_partition *)entry;

        uint64_t sectors;

        if (is_guid_empty(part->typeGUID))
            continue;

        if (part->firstLBA > part->lastLBA ||
            part->firstLBA < header->firstUsableLBA ||
            part->lastLBA > header->lastUsableLBA ||
            part->lastLBA >= disk_sectors) {

            pr_warning(
                "BLK: %s: ignoring invalid GPT partition %u\n",
                disk->name,
                i + 1
            );

            continue;
        }

        sectors = part->lastLBA - part->firstLBA + 1;

        res = __blk_add_disk_partition(
            disk,
            i + 1,
            part->firstLBA,
            sectors
        );

        if (res < 0) {
            pr_err(
                "BLK: %s: failed to register GPT partition %u (%d)\n",
                disk->name,
                i + 1,
                res
            );

            goto out;
        }
    }

    res = 0;

out:
    kfree(part_entries);
    return res;
}