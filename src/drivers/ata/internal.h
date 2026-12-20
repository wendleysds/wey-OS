#ifndef _ATA_INTERNAL_H
#define _ATA_INTERNAL_H

#include <device/blkdev.h>
#include <stdbool.h>
#include <stdint.h>

#define ATA_SECTOR_SIZE     512
#define ATA_WORDS_PER_SEC   256
#define ATA_MAX_PARTITIONS  16

#define ATA_MAJOR_IDE       3
#define ATA_MAJOR_AHCI      8

/* ATA Commands */
#define ATA_CMD_READ_PIO           0x20
#define ATA_CMD_READ_PIO_EXT       0x24
#define ATA_CMD_READ_DMA           0xC8
#define ATA_CMD_READ_DMA_EXT       0x25
#define ATA_CMD_WRITE_PIO          0x30
#define ATA_CMD_WRITE_PIO_EXT      0x34
#define ATA_CMD_WRITE_DMA          0xCA
#define ATA_CMD_WRITE_DMA_EXT      0x35
#define ATA_CMD_READ_FPDMA_QUEUED  0x60
#define ATA_CMD_WRITE_FPDMA_QUEUED 0x61
#define ATA_CMD_CACHE_FLUSH        0xE7
#define ATA_CMD_CACHE_FLUSH_EXT    0xEA
#define ATA_CMD_PACKET             0xA0
#define ATA_CMD_IDENTIFY_PACKET    0xA1
#define ATA_CMD_IDENTIFY           0xEC

/* ATAPI Commands */
#define ATAPI_CMD_READ  0xA8
#define ATAPI_CMD_EJECT 0x1B

/* ATA Status Register bits */
#define ATA_SR_BSY  0x80
#define ATA_SR_DRDY 0x40
#define ATA_SR_DF   0x20
#define ATA_SR_DSC  0x10
#define ATA_SR_DRQ  0x08
#define ATA_SR_CORR 0x04
#define ATA_SR_IDX  0x02
#define ATA_SR_ERR  0x01

/* ATA Error Register bits */
#define ATA_ER_BBK   0x80
#define ATA_ER_UNC   0x40
#define ATA_ER_MC    0x20
#define ATA_ER_IDNF  0x10
#define ATA_ER_MCR   0x08
#define ATA_ER_ABRT  0x04
#define ATA_ER_TK0NF 0x02
#define ATA_ER_AMNF  0x01

enum ata_dev_type {
	ATA_DEV_NONE = 0,
	ATA_DEV_PATA,
	ATA_DEV_PATAPI,
	ATA_DEV_SATA,
	ATA_DEV_SATAPI,
};

struct ata_device_info {
	uint64_t sectors;
	uint32_t sec_size;
	bool lba48;
	bool dma;
	bool ncq;
	uint8_t ncq_depth;
	char model[41];
	char serial[21];
	char firmware[9];
};

struct ata_device;

struct ata_transport_ops {
	int (*submit)(struct ata_device *dev, struct request *req);
	int (*flush)(struct ata_device *dev);
};

struct ata_device {
	enum ata_dev_type type;
	struct ata_device_info info;
	const struct ata_transport_ops *ops;
	void *priv;            /* Transport-specific state (ide_device or ahci_port) */
	struct gendisk *disk;
};

/* Common IDENTIFY parser */
void ata_parse_identify(struct ata_device_info *info, const uint16_t *id_buf);

/* Common block device registration */
int ata_register_disk(struct ata_device *dev, unsigned int major, const char *prefix, int index);
void ata_unregister_disk(struct ata_device *dev);

#endif
