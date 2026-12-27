#ifndef _VFATFS_INTERNAL_H
#define _VFATFS_INTERNAL_H

#include <fs/vfs.h>
#include <def/compile.h>
#include <sync/spinlock.h>
#include <sync/rwlock.h>
#include <stdint.h>
#include <stdbool.h>

#define FAT_INVAL 0xFFFFFFFF

#define FAT_SIGNATURE 0x29
#define FAT_ENTRY_SIZE 0x02
#define FAT_BAD_SECTOR 0xFF7
#define FAT_UNUSED 0x00

/* FAT File/Directory attributes */
#define VFAT_ATTR_READ_ONLY 0x01
#define VFAT_ATTR_HIDDEN    0x02
#define VFAT_ATTR_SYSTEM    0x04
#define VFAT_ATTR_VOLUME_ID 0x08
#define VFAT_ATTR_DIRECTORY 0x10
#define VFAT_ATTR_ARCHIVE   0x20

#define VFAT_ATTR_LONG_NAME \
	(VFAT_ATTR_READ_ONLY | VFAT_ATTR_HIDDEN \
	| VFAT_ATTR_SYSTEM | VFAT_ATTR_VOLUME_ID)

#define VFAT_ATTR_LONG_NAME_MASK \
	(VFAT_ATTR_READ_ONLY | VFAT_ATTR_HIDDEN \
	| VFAT_ATTR_SYSTEM | VFAT_ATTR_VOLUME_ID \
	| VFAT_ATTR_DIRECTORY | VFAT_ATTR_ARCHIVE)

#define VFAT_MAX_NAME 255
#define VFAT_SFN_LEN  11
#define VFAT_DIRENT_SIZE 32
#define VFAT_LFN_CHARS_PER_ENTRY 13
#define VFAT_MAX_LFN_ENTRIES ((VFAT_MAX_NAME + VFAT_LFN_CHARS_PER_ENTRY - 1) / VFAT_LFN_CHARS_PER_ENTRY)

#define VFAT_FSINFO_LEAD_SIG   0x41615252
#define VFAT_FSINFO_STRUCT_SIG 0x61417272
#define VFAT_FSINFO_TRAIL_SIG  0xAA550000

typedef enum {
	FAT_TYPE_12,
	FAT_TYPE_16,
	FAT_TYPE_32,
	FAT_TYPE_INVALID,
	FAT_TYPES_COUNT
} fat_type_t;

struct fat_boot_sector {
	uint8_t jmpBoot[3];
	uint8_t OEMName[8];
	uint16_t bytesPerSec;
	uint8_t secPerClus;
	uint16_t rsvdSecCnt;
	uint8_t numFATs;
	uint16_t rootEntCnt;
	uint16_t totSec16;
	uint8_t mediaType;
	uint16_t FATSz16;
	uint16_t secPerTrk;
	uint16_t numHeads;
	uint32_t hiddSec;
	uint32_t totSec32;
} __packed;

struct fat_extended_boot_sector {
	uint8_t drvNum;
	uint8_t reserved1;
	uint8_t bootSig;
	uint32_t volID;
	uint8_t volLab[11];
	uint8_t filSysType[8];
} __packed;

struct fat32_extended_boot_sector {
	uint32_t FATSz32;
	uint16_t extFlags;
	uint16_t FSVer;
	uint32_t rootClus;
	uint16_t FSInfo;
	uint16_t BkBootSec;
	uint8_t reserved[12];
	uint8_t drvNum;
	uint8_t reserved1;
	uint8_t bootSig;
	uint32_t volID;
	uint8_t volLab[11];
	uint8_t filSysType[8];
} __packed;

struct fat_legacy_entry {
	uint8_t name[11];
	uint8_t attr;
	uint8_t NTRes;
	uint8_t crtTimeTenth;
	uint16_t crtTime;
	uint16_t crtDate;
	uint16_t lstAccDate;
	uint16_t fstClusHI;
	uint16_t wrtTime;
	uint16_t wrtDate;
	uint16_t fstClusLO;
	uint32_t fileSize;
} __packed;

struct fat_fsinfo {
	uint32_t leadSignature;   /* 0x41615252 ("RRaA") */
	uint8_t reserved1[480];
	uint32_t structSignature; /* 0x61417272 ("rrAa") */
	uint32_t freeClusterCount;
	uint32_t nextFreeCluster;
	uint8_t reserved2[12];
	uint32_t trailSignature;  /* 0xAA550000 */
} __packed;

struct fat_long_entry {
	uint8_t ord;
	uint16_t name1[5];   /* Characters 1-5 */
	uint8_t attr;        /* Must be VFAT_ATTR_LONG_NAME */
	uint8_t type;
	uint8_t chksum;
	uint16_t name2[6];   /* Characters 6-11 */
	uint16_t fstClusLO;  /* Must be 0 */
	uint16_t name3[2];   /* Characters 12-13 */
} __packed;

struct fat_header {
	struct fat_boot_sector boot;
	union {
		struct fat_extended_boot_sector   fat12;
		struct fat_extended_boot_sector   fat16;
		struct fat32_extended_boot_sector fat32;
	} extended;
};

struct fatfs {
	fat_type_t type;
	struct fat_header headers;
	struct blkdev *bdev;

	struct {
		union {
			uint8_t  *fat12;
			uint16_t *fat16;
			uint32_t *fat32;
			void     *raw;
		} table;

		uint32_t table_start_sector;
		uint32_t table_sectors;
		uint32_t table_size_bytes;
		uint32_t dirty_min_sec;
		uint32_t dirty_max_sec;
		bool dirty;
		spinlock_t lock;
	} fat_cache;

	struct fat_fsinfo fsInfo;
	bool fsinfo_valid;
	bool fsinfo_dirty;

	uint32_t bytes_per_sec;
	uint32_t sec_per_clus;
	uint32_t sec_ratio;
	uint32_t clusterSize;
	uint32_t totalClusters;
	uint32_t firstDataSector;
	uint32_t rootSector;
	uint32_t rootDirSectors;
	uint32_t rootClus;
	ino_t next_inode_number;

	spinlock_t lock;
};

struct fat_inode {
	struct inode node;
	uint32_t start_cluster;
	uint8_t attr;
	bool is_root;
	bool is_fixed_root;

	/* On-disk location of the short directory entry (for non-root entries) */
	uint32_t dir_sector;
	uint32_t dir_offset;

	struct rw_lock rw_lock;
};

/* Operations tables */
extern const struct inode_operations vfat_iops;
extern const struct file_operations vfat_dir_fops;
extern const struct file_operations vfat_file_fops;

/* Superblock / FAT helpers */
uint32_t vfat_cluster_to_lba(const struct fatfs *fs, uint32_t cluster);
bool vfat_is_eof(const struct fatfs *fs, uint32_t cluster);
uint32_t vfat_get_eof(const struct fatfs *fs);
uint32_t vfat_next_cluster(struct fatfs *fs, uint32_t cluster);
int vfat_set_fat_entry(struct fatfs *fs, uint32_t cluster, uint32_t value);
uint32_t vfat_find_free_cluster(struct fatfs *fs);
uint32_t vfat_alloc_cluster(struct fatfs *fs);
uint32_t vfat_append_cluster(struct fatfs *fs, uint32_t from);
int vfat_free_chain(struct fatfs *fs, uint32_t start_cluster);
int vfat_flush_fat(struct fatfs *fs);

int vfat_read_sectors(struct fatfs *fs, uint32_t lba, uint32_t count, void *buf);
int vfat_write_sectors(struct fatfs *fs, uint32_t lba, uint32_t count, const void *buf);
int vfat_zero_cluster(struct fatfs *fs, uint32_t cluster);
int vfat_update_dir_entry(struct fatfs *fs, struct fat_inode *fat_ino);

/* Inode helpers */
static inline struct fat_inode *VFAT_I(struct inode *inode) {
	return container_of(inode, struct fat_inode, node);
}

static inline struct fatfs *VFAT_SB(struct super_block *sb) {
	return (struct fatfs *)sb->private_data;
}

static inline uint32_t vfat_entry_first_cluster(const struct fat_legacy_entry *entry) {
	return ((uint32_t)entry->fstClusHI << 16) | entry->fstClusLO;
}

static inline void vfat_entry_set_cluster(struct fat_legacy_entry *entry, uint32_t cluster) {
	entry->fstClusHI = (uint16_t)(cluster >> 16);
	entry->fstClusLO = (uint16_t)(cluster & 0xFFFF);
}

/* Name helpers */
uint8_t vfat_lfn_checksum(const uint8_t *short_name);
void vfat_lfn_parse_entry(const struct fat_long_entry *lentry, char *long_name, uint8_t *len_out);
void vfat_lfn_fill_entry(struct fat_long_entry *lentry, const char *name, size_t len, uint8_t seq, bool is_last, uint8_t chksum);
void vfat_sfn_to_name(const uint8_t *sfn, uint8_t ntres, char *out);
void vfat_name_generate_short(const char *name, size_t len, uint8_t *out);
void vfat_name_append_tilde(uint8_t *outname, int n);
bool vfat_name_is_valid_sfn(const char *name, size_t len);
bool vfat_name_needs_lfn(const char *name, size_t len, uint8_t *ntres_out);
int vfat_name_cmp_ci(const char *a, const char *b, size_t len);

struct vfat_dir_slot {
	uint32_t lba;
	uint32_t off;
};

struct vfat_dir_entry_info {
	const struct fat_legacy_entry *entry;
	const char *name;
	size_t name_len;
	uint32_t dir_sector;
	uint32_t dir_offset;
	uint32_t entries_per_sec;
	uint32_t entry_index;
	const struct vfat_dir_slot *lfn_slots;
	uint8_t lfn_slot_count;
};

/*
 * Return 0 to continue iteration, >0 to stop early with that code, <0 on error.
 */
typedef int (*vfat_dir_cb_t)(const struct vfat_dir_entry_info *info, void *data);

/* Directory walker (caller must hold fat_dir->rw_lock) */
int vfat_dir_walk(struct fatfs *fs, struct fat_inode *fat_dir, bool skip_dots, vfat_dir_cb_t cb, void *data);

static inline bool vfat_is_dot_or_dotdot(const uint8_t *name) {
	return name[0] == '.' && (name[1] == ' ' || (name[1] == '.' && name[2] == ' '));
}

/* Truncate helper */
int vfat_do_truncate(struct inode *inode, off_t new_size);

#endif