#ifndef __PARTITIONS_INTERNAL_H__
#define __PARTITIONS_INTERNAL_H__

#include <sys/types.h>
#include <def/compile.h>

struct blkdev;
struct gendisk;

#define MBR_PARTITION_TABLE     0x1BE
#define MBR_PARTITION_COUNT     4
#define MBR_PARTITION_ENTRY_SZ  16
#define MBR_SIGNATURE_OFFSET    0x1FE
#define MBR_SIGNATURE_VALUE     0xAA55

#define MBR_TYPE_EMPTY        0x00
#define MBR_TYPE_FAT12        0x01
#define MBR_TYPE_FAT16        0x06
#define MBR_TYPE_EXTENDED     0x05
#define MBR_TYPE_LINUX        0x83
#define MBR_TYPE_LINUX_SWAP   0x82
#define MBR_TYPE_GPT_PROTECT  0xEE

#define MBR_PARTITION_ENTRY(mbr, index) \
    ((uint8_t*)(mbr) + MBR_PARTITION_TABLE + \
    ((index) * MBR_PARTITION_ENTRY_SZ))

#define GPT_HEADER_SIGNATURE      "EFI PART"
#define GPT_HEADER_LBA            1
#define GPT_HEADER_SIGNATURE_SZ   8

#define GPT_SIGNATURE_OFFSET      0x00
#define GPT_REVISION_OFFSET       0x08
#define GPT_HEADER_SIZE_OFFSET    0x0C
#define GPT_CURRENT_LBA_OFFSET    0x18
#define GPT_BACKUP_LBA_OFFSET     0x20
#define GPT_FIRST_USABLE_OFFSET   0x28
#define GPT_LAST_USABLE_OFFSET    0x30
#define GPT_DISK_GUID_OFFSET      0x38
#define GPT_PART_LBA_OFFSET       0x48
#define GPT_PART_COUNT_OFFSET     0x50
#define GPT_PART_SIZE_OFFSET      0x54
#define GPT_PART_ARRAY_CRC_OFFSET 0x58

#define GPT_U32(ptr, off) (*(uint32_t*)((uint8_t*)(ptr) + (off)))
#define GPT_U64(ptr, off) (*(uint64_t*)((uint8_t*)(ptr) + (off)))

#define GPT_PART_ENTRY(array, size, index) \
    ((uint8_t*)(array) + ((index) * (size)))

struct mbr_partition{
	uint8_t status;
	uint8_t chsFirst[3];
	uint8_t type;
	uint8_t chsLast[3];
	uint32_t lbaStart;
	uint32_t totalSectors;
} __packed;

struct gpt_partition{
	uint8_t typeGUID[16];
	uint8_t uniqueGUID[16];
	uint64_t firstLBA;
	uint64_t lastLBA;
	uint64_t attributes;
	uint16_t name[36];
} __packed;

struct gpt_header{
	uint64_t signature;
	uint32_t revision;
	uint32_t headerSize;
	uint32_t headerCRC32;
	uint32_t reserved;
	uint64_t currentLBA;
	uint64_t backupLBA;
	uint64_t firstUsableLBA;
	uint64_t lastUsableLBA;
	uint8_t  diskGUID[16];
	uint64_t partEntryStartingLBA;
	uint32_t numPartEntries;
	uint32_t partEntrySize;
	uint32_t partEntryArrayCRC32;
} __packed;

typedef enum {
	PARTITION_MBR,
	PARTITION_GPT,
	PARTITION_NONE,
} partition_entry_t;

int __parse_gpt_partitions(struct gendisk *disk, uint8_t *sec1);
int __parse_mbr_partitions(struct gendisk *disk, uint8_t *sec1);
int __block_read(struct blkdev* dev, sector_t sector, size_t nr_sectors, void* buffer);
int __blk_add_disk_partition(struct gendisk *disk, uint32_t index, uint64_t start_lba, uint64_t nr_sectors);

#endif /* __PARTITIONS_INTERNAL_H__ */
