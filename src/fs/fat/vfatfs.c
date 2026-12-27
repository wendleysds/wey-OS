#include <kernel/device.h>
#include <kernel/init.h>
#include <device/blkdev.h>
#include <fs/dcache.h>
#include <fs/vfs.h>
#include <mm/kheap.h>
#include <lib/list.h>
#include <lib/string.h>
#include <def/errno.h>
#include <uapi/sys/stat.h>

#include "vfatfs_internal.h"

static struct inode *vfat_alloc_inode(struct super_block *sb) {
	struct fat_inode *fat_ino = kzalloc(sizeof(struct fat_inode));
	if (!fat_ino)
		return NULL;

	struct fatfs *fs = VFAT_SB(sb);
	spin_lock(&fs->lock);
	fat_ino->node.ino = fs->next_inode_number++;
	spin_unlock(&fs->lock);

	init_rwlock(&fat_ino->rw_lock);
	return &fat_ino->node;
}

static void vfat_destroy_inode(struct inode *ino) {
	struct fat_inode *fat_ino = VFAT_I(ino);
	kfree(fat_ino);
}

static const struct super_operations vfat_super_ops = {
	.alloc_inode = vfat_alloc_inode,
	.destroy_inode = vfat_destroy_inode,
};

int vfat_read_sectors(struct fatfs *fs, uint32_t lba, uint32_t count, void *buf) {
	return blk_read(fs->bdev, (sector_t)lba * fs->sec_ratio, count * fs->sec_ratio, buf);
}

int vfat_write_sectors(struct fatfs *fs, uint32_t lba, uint32_t count, const void *buf) {
	return blk_write(fs->bdev, (sector_t)lba * fs->sec_ratio, count * fs->sec_ratio, buf);
}

uint32_t vfat_cluster_to_lba(const struct fatfs *fs, uint32_t cluster) {
	return fs->firstDataSector + ((cluster - 2) * fs->sec_per_clus);
}

int vfat_zero_cluster(struct fatfs *fs, uint32_t cluster) {
	/* Write in multi-sector chunks (capped at 8 sectors / ~4KB) to reduce I/O ops */
	uint32_t chunk = fs->sec_per_clus < 8 ? fs->sec_per_clus : 8;
	uint8_t *zero = kzalloc(chunk * fs->bytes_per_sec);
	if (!zero) {
		chunk = 1;
		zero = kzalloc(fs->bytes_per_sec);
		if (!zero)
			return -ENOMEM;
	}

	uint32_t lba = vfat_cluster_to_lba(fs, cluster);
	uint32_t rem = fs->sec_per_clus;
	int ret = 0;

	while (rem > 0) {
		uint32_t n = rem < chunk ? rem : chunk;
		ret = vfat_write_sectors(fs, lba, n, zero);
		if (ret < 0)
			break;
		lba += n;
		rem -= n;
	}

	kfree(zero);
	return ret;
}

int vfat_update_dir_entry(struct fatfs *fs, struct fat_inode *fat_ino) {
	if (fat_ino->is_root || fat_ino->dir_sector == 0)
		return 0;

	uint8_t *sec_buf = kmalloc(fs->bytes_per_sec);
	if (!sec_buf)
		return -ENOMEM;

	int ret = vfat_read_sectors(fs, fat_ino->dir_sector, 1, sec_buf);
	if (ret < 0) {
		kfree(sec_buf);
		return ret;
	}

	struct fat_legacy_entry *entry = (struct fat_legacy_entry *)(sec_buf + fat_ino->dir_offset);
	vfat_entry_set_cluster(entry, fat_ino->start_cluster);
	entry->attr = fat_ino->attr;
	if (!S_ISDIR(fat_ino->node.mode))
		entry->fileSize = (uint32_t)fat_ino->node.size;

	ret = vfat_write_sectors(fs, fat_ino->dir_sector, 1, sec_buf);
	kfree(sec_buf);
	return ret;
}

static bool vfat_fsinfo_valid(const struct fat_fsinfo *info) {
	return (
		info->leadSignature   == VFAT_FSINFO_LEAD_SIG   &&
		info->structSignature == VFAT_FSINFO_STRUCT_SIG &&
		info->trailSignature  == VFAT_FSINFO_TRAIL_SIG
	);
}

bool vfat_is_eof(const struct fatfs *fs, uint32_t cluster) {
	switch (fs->type) {
		case FAT_TYPE_12: return cluster >= 0x0FF8;
		case FAT_TYPE_16: return cluster >= 0xFFF8;
		case FAT_TYPE_32: return cluster >= 0x0FFFFFF8;
		default: return true;
	}
}

uint32_t vfat_get_eof(const struct fatfs *fs) {
	switch (fs->type) {
		case FAT_TYPE_12: return 0x0FFF;
		case FAT_TYPE_16: return 0xFFFF;
		case FAT_TYPE_32: return 0x0FFFFFFF;
		default: return 0x0FFFFFFF;
	}
}

static uint32_t vfat_fat_get_unlocked(struct fatfs *fs, uint32_t cluster) {
	switch (fs->type) {
		case FAT_TYPE_12: {
			uint32_t offset = cluster + (cluster / 2);
			if (offset + 1 >= fs->fat_cache.table_size_bytes)
				return 0x0FFF;

			uint8_t b0 = fs->fat_cache.table.fat12[offset];
			uint8_t b1 = fs->fat_cache.table.fat12[offset + 1];

			return cluster & 1
				? ((uint32_t)(b0 >> 4) | ((uint32_t)b1 << 4)) & 0x0FFF
				: ((uint32_t)b0 | (((uint32_t)b1 & 0x0F) << 8)) & 0x0FFF;
		}
		case FAT_TYPE_16: {
			if ((cluster + 1) * sizeof(uint16_t) > fs->fat_cache.table_size_bytes)
				return 0xFFFF;
			return (uint32_t)fs->fat_cache.table.fat16[cluster];
		}
		case FAT_TYPE_32: {
			if ((cluster + 1) * sizeof(uint32_t) > fs->fat_cache.table_size_bytes)
				return 0x0FFFFFFF;
			return fs->fat_cache.table.fat32[cluster] & 0x0FFFFFFF;
		}
		default: return FAT_INVAL;
	}
}

static void vfat_fat_mark_dirty(struct fatfs *fs, uint32_t byte_start, uint32_t byte_end) {
	uint32_t sec_min = byte_start / fs->bytes_per_sec;
	uint32_t sec_max = byte_end / fs->bytes_per_sec;

	if (sec_max >= fs->fat_cache.table_sectors)
		sec_max = fs->fat_cache.table_sectors - 1;

	if (!fs->fat_cache.dirty) {
		fs->fat_cache.dirty = true;
		fs->fat_cache.dirty_min_sec = sec_min;
		fs->fat_cache.dirty_max_sec = sec_max;
	} else {
		if (sec_min < fs->fat_cache.dirty_min_sec)
			fs->fat_cache.dirty_min_sec = sec_min;
		if (sec_max > fs->fat_cache.dirty_max_sec)
			fs->fat_cache.dirty_max_sec = sec_max;
	}
}

static int vfat_fat_set_unlocked(struct fatfs *fs, uint32_t cluster, uint32_t value) {
	uint32_t byte_start, byte_end;

	switch (fs->type) {
		case FAT_TYPE_12: {
			uint32_t offset = cluster + (cluster / 2);
			if (offset + 1 >= fs->fat_cache.table_size_bytes)
				return -ENOSPC;

			uint16_t cur = 
				(uint16_t)fs->fat_cache.table.fat12[offset] |
			    ((uint16_t)fs->fat_cache.table.fat12[offset + 1] << 8);

			if (cluster & 1) {
				cur = (cur & 0x000F) | (uint16_t)((value & 0x0FFF) << 4);
			} else {
				cur = (cur & 0xF000) | (uint16_t)(value & 0x0FFF);
			}

			fs->fat_cache.table.fat12[offset] = (uint8_t)(cur & 0xFF);
			fs->fat_cache.table.fat12[offset + 1] = (uint8_t)((cur >> 8) & 0xFF);
			byte_start = offset;
			byte_end = offset + 1;
			break;
		}
		case FAT_TYPE_16:
			if ((cluster + 1) * sizeof(uint16_t) > fs->fat_cache.table_size_bytes)
				return -ENOSPC;

			fs->fat_cache.table.fat16[cluster] = (uint16_t)(value & 0xFFFF);
			byte_start = cluster * sizeof(uint16_t);
			byte_end = byte_start + sizeof(uint16_t) - 1;
			break;
		case FAT_TYPE_32:
			if ((cluster + 1) * sizeof(uint32_t) > fs->fat_cache.table_size_bytes)
				return -ENOSPC;

			fs->fat_cache.table.fat32[cluster] =
				(fs->fat_cache.table.fat32[cluster] & 0xF0000000) |
				(value & 0x0FFFFFFF);

			byte_start = cluster * sizeof(uint32_t);
			byte_end = byte_start + sizeof(uint32_t) - 1;
			break;
		default: return -EINVAL;
	}

	vfat_fat_mark_dirty(fs, byte_start, byte_end);
	return 0;
}

uint32_t vfat_next_cluster(struct fatfs *fs, uint32_t cluster) {
	if (cluster < 2)
		return vfat_get_eof(fs);

	spin_lock(&fs->fat_cache.lock);
	uint32_t next = vfat_fat_get_unlocked(fs, cluster);
	spin_unlock(&fs->fat_cache.lock);
	return next;
}

int vfat_set_fat_entry(struct fatfs *fs, uint32_t cluster, uint32_t value) {
	if (cluster < 2)
		return -EINVAL;

	spin_lock(&fs->fat_cache.lock);
	int ret = vfat_fat_set_unlocked(fs, cluster, value);
	spin_unlock(&fs->fat_cache.lock);
	return ret;
}

uint32_t vfat_find_free_cluster(struct fatfs *fs) {
	uint32_t max_cluster = fs->totalClusters + 2;

	spin_lock(&fs->fat_cache.lock);

	uint32_t start = 2;
	if (fs->type == FAT_TYPE_32 && fs->fsinfo_valid) {
		uint32_t hint = fs->fsInfo.nextFreeCluster;
		if (hint >= 2 && hint < max_cluster)
			start = hint;
	}

	for (uint32_t i = start; i < max_cluster; i++) {
		if (vfat_fat_get_unlocked(fs, i) == FAT_UNUSED) {
			if (fs->type == FAT_TYPE_32 && fs->fsinfo_valid) {
				fs->fsInfo.nextFreeCluster = i + 1;
				fs->fsinfo_dirty = true;
			}
			spin_unlock(&fs->fat_cache.lock);
			return i;
		}
	}

	for (uint32_t i = 2; i < start; i++) {
		if (vfat_fat_get_unlocked(fs, i) == FAT_UNUSED) {
			if (fs->type == FAT_TYPE_32 && fs->fsinfo_valid) {
				fs->fsInfo.nextFreeCluster = i + 1;
				fs->fsinfo_dirty = true;
			}
			spin_unlock(&fs->fat_cache.lock);
			return i;
		}
	}

	spin_unlock(&fs->fat_cache.lock);
	return FAT_INVAL;
}

uint32_t vfat_alloc_cluster(struct fatfs *fs) {
	uint32_t clus = vfat_find_free_cluster(fs);
	if (clus == FAT_INVAL)
		return FAT_INVAL;

	if (vfat_set_fat_entry(fs, clus, vfat_get_eof(fs)) < 0)
		return FAT_INVAL;

	if (fs->type == FAT_TYPE_32 && fs->fsinfo_valid && fs->fsInfo.freeClusterCount != 0xFFFFFFFF &&
	    fs->fsInfo.freeClusterCount > 0) {
		fs->fsInfo.freeClusterCount--;
		fs->fsinfo_dirty = true;
	}

	return clus;
}

uint32_t vfat_append_cluster(struct fatfs *fs, uint32_t from) {
	uint32_t clus = vfat_alloc_cluster(fs);
	if (clus == FAT_INVAL)
		return FAT_INVAL;

	if (from >= 2) {
		if (vfat_set_fat_entry(fs, from, clus) < 0) {
			vfat_set_fat_entry(fs, clus, FAT_UNUSED);
			return FAT_INVAL;
		}
	}

	return clus;
}

int vfat_free_chain(struct fatfs *fs, uint32_t start_cluster) {
	if (start_cluster < 2 || vfat_is_eof(fs, start_cluster))
		return 0;

	spin_lock(&fs->fat_cache.lock);

	uint32_t cluster = start_cluster;
	uint32_t freed = 0;
	while (cluster >= 2 && !vfat_is_eof(fs, cluster) && cluster < fs->totalClusters + 2) {
		uint32_t next = vfat_fat_get_unlocked(fs, cluster);
		vfat_fat_set_unlocked(fs, cluster, FAT_UNUSED);
		freed++;
		if (next < 2 || next == FAT_INVAL)
			break;
		cluster = next;
	}

	if (fs->type == FAT_TYPE_32 && fs->fsinfo_valid && fs->fsInfo.freeClusterCount != 0xFFFFFFFF) {
		fs->fsInfo.freeClusterCount += freed;
		fs->fsinfo_dirty = true;
	}

	spin_unlock(&fs->fat_cache.lock);
	return 0;
}

int vfat_flush_fat(struct fatfs *fs) {
	int ret = 0;

	spin_lock(&fs->fat_cache.lock);
	bool fat_dirty = fs->fat_cache.dirty;
	uint32_t min_sec = fs->fat_cache.dirty_min_sec;
	uint32_t max_sec = fs->fat_cache.dirty_max_sec;
	bool info_dirty = fs->fsinfo_dirty;
	spin_unlock(&fs->fat_cache.lock);

	if (fat_dirty) {
		uint32_t count = max_sec - min_sec + 1;
		uint32_t byte_off = min_sec * fs->bytes_per_sec;
		const uint8_t *src = (const uint8_t *)fs->fat_cache.table.raw + byte_off;
		uint32_t num_fats = fs->headers.boot.numFATs ? fs->headers.boot.numFATs : 1;

		for (uint32_t i = 0; i < num_fats; i++) {
			uint32_t lba = fs->fat_cache.table_start_sector + (i * fs->fat_cache.table_sectors) + min_sec;
			ret = vfat_write_sectors(fs, lba, count, src);
			if (ret < 0)
				return ret;
		}
		spin_lock(&fs->fat_cache.lock);
		/* Only clear dirty if no new writes extended the range concurrently */
		if (fs->fat_cache.dirty_min_sec >= min_sec && fs->fat_cache.dirty_max_sec <= max_sec) {
			fs->fat_cache.dirty = false;
		}
		spin_unlock(&fs->fat_cache.lock);
	}

	if (info_dirty && fs->type == FAT_TYPE_32 && fs->fsinfo_valid && fs->headers.extended.fat32.FSInfo != 0) {
		uint8_t *buf = kzalloc(fs->bytes_per_sec);
		if (!buf)
			return -ENOMEM;
		memcpy(buf, &fs->fsInfo, sizeof(fs->fsInfo));
		ret = vfat_write_sectors(fs, fs->headers.extended.fat32.FSInfo, 1, buf);
		kfree(buf);
		if (ret < 0)
			return ret;

		spin_lock(&fs->fat_cache.lock);
		fs->fsinfo_dirty = false;
		spin_unlock(&fs->fat_cache.lock);
	}

	return 0;
}

static inline char ascii_toupper(char c) {
	return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}

static inline char ascii_tolower(char c) {
	return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

int vfat_name_cmp_ci(const char *a, const char *b, size_t len) {
	for (size_t i = 0; i < len; i++) {
		char ca = ascii_tolower(a[i]);
		char cb = ascii_tolower(b[i]);
		if (ca != cb)
			return (unsigned char)ca - (unsigned char)cb;
	}
	return 0;
}

static bool is_illegal_sfn_char(char c) {
	if ((unsigned char)c < 0x20)
		return true;
	return c == '"' || c == '*' || c == '+' || c == ',' || c == '.' ||
	       c == '/' || c == ':' || c == ';' || c == '<' || c == '=' ||
	       c == '>' || c == '?' || c == '[' || c == '\\' || c == ']' ||
	       c == '|';
}

static inline char convert_sfn_char(char c) {
	if (is_illegal_sfn_char(c))
		return '_';

	return ascii_toupper(c);
}

uint8_t vfat_lfn_checksum(const uint8_t *short_name) {
	uint8_t sum = 0;
	for (uint8_t i = 0; i < VFAT_SFN_LEN; i++) {
		sum = (uint8_t)(((sum & 1) ? 0x80 : 0) + (sum >> 1) + short_name[i]);
	}
	return sum;
}

void vfat_lfn_parse_entry(const struct fat_long_entry *lentry, char *long_name, uint8_t *len_out) {
	uint8_t seq = lentry->ord & 0x3F;
	if (seq == 0)
		return;

	int idx = (seq - 1) * 13;
	if (idx < 0 || idx >= VFAT_MAX_NAME)
		return;

	uint16_t chars[13];
	for (int k = 0; k < 5; k++) chars[k] = lentry->name1[k];
	for (int k = 0; k < 6; k++) chars[5 + k] = lentry->name2[k];
	for (int k = 0; k < 2; k++) chars[11 + k] = lentry->name3[k];

	int end = idx;
	for (int k = 0; k < 13 && idx + k < VFAT_MAX_NAME; k++) {
		uint16_t ch = chars[k];
		if (ch == 0x0000 || ch == 0xFFFF) {
			long_name[idx + k] = '\0';
			end = idx + k;
			break;
		}
		long_name[idx + k] = (ch < 0x80) ? (char)ch : '?';
		end = idx + k + 1;
	}

	if ((lentry->ord & 0x40) && len_out) {
		long_name[end] = '\0';
		*len_out = (uint8_t)end;
	}
}

void vfat_lfn_fill_entry(
	struct fat_long_entry *lentry,
	const char *name,
	size_t len,
	uint8_t seq,
	bool is_last,
	uint8_t chksum
) {
	memset(lentry, 0, sizeof(*lentry));
	lentry->ord = is_last ? (uint8_t)(seq | 0x40) : seq;
	lentry->attr = VFAT_ATTR_LONG_NAME;
	lentry->type = 0;
	lentry->chksum = chksum;
	lentry->fstClusLO = 0;

	uint16_t chars[VFAT_LFN_CHARS_PER_ENTRY];
	size_t start = (size_t)(seq - 1) * VFAT_LFN_CHARS_PER_ENTRY;

	for (size_t k = 0; k < VFAT_LFN_CHARS_PER_ENTRY; k++) {
		size_t idx = start + k;
		if (idx < len)
			chars[k] = (uint16_t)(unsigned char)name[idx];
		else if (idx == len)
			chars[k] = 0x0000;
		else
			chars[k] = 0xFFFF;
	}

	for (int k = 0; k < 5; k++) lentry->name1[k] = chars[k];
	for (int k = 0; k < 6; k++) lentry->name2[k] = chars[5 + k];
	for (int k = 0; k < 2; k++) lentry->name3[k] = chars[11 + k];
}

void vfat_sfn_to_name(const uint8_t *sfn, uint8_t ntres, char *out) {
	int base_end = 8;
	while (base_end > 0 && sfn[base_end - 1] == ' ')
		base_end--;

	int pos = 0;
	for (int i = 0; i < base_end; i++) {
		char c = (char)sfn[i];
		if (i == 0 && (uint8_t)c == 0x05)
			c = (char)0xE5;
		if (ntres & 0x08)
			c = ascii_tolower(c);
		out[pos++] = c;
	}

	int ext_end = 3;
	while (ext_end > 0 && sfn[8 + ext_end - 1] == ' ')
		ext_end--;

	if (ext_end > 0) {
		out[pos++] = '.';
		for (int i = 0; i < ext_end; i++) {
			char c = (char)sfn[8 + i];
			if (ntres & 0x10)
				c = ascii_tolower(c);
			out[pos++] = c;
		}
	}

	out[pos] = '\0';
}

bool vfat_name_is_valid_sfn(const char *name, size_t len) {
	if (len == 0)
		return false;

	int dot = -1;
	for (size_t i = 0; i < len; i++) {
		if (name[i] == '.') {
			if (dot != -1)
				return false; /* multiple dots */
			dot = (int)i;
		} else if (name[i] == ' ' || is_illegal_sfn_char(name[i])) {
			return false;
		}
	}

	if (dot == 0)
		return false;

	size_t base_len = (dot == -1) ? len : (size_t)dot;
	size_t ext_len = (dot == -1) ? 0 : (len - (size_t)dot - 1);

	return base_len >= 1 && base_len <= 8 && ext_len <= 3;
}

bool vfat_name_needs_lfn(const char *name, size_t len, uint8_t *ntres_out) {
	uint8_t ntres = 0;

	if (!vfat_name_is_valid_sfn(name, len)) {
		if (ntres_out) *ntres_out = 0;
		return true;
	}

	int dot = -1;
	for (size_t i = 0; i < len; i++) {
		if (name[i] == '.') {
			dot = (int)i;
			break;
		}
	}

	size_t base_end = (dot == -1) ? len : (size_t)dot;
	bool base_upper = false, base_lower = false;
	for (size_t i = 0; i < base_end; i++) {
		if (name[i] >= 'A' && name[i] <= 'Z') base_upper = true;
		else if (name[i] >= 'a' && name[i] <= 'z') base_lower = true;
	}
	if (base_upper && base_lower) {
		if (ntres_out) *ntres_out = 0;
		return true;
	}
	if (base_lower)
		ntres |= 0x08;

	if (dot != -1) {
		bool ext_upper = false, ext_lower = false;
		for (size_t i = (size_t)dot + 1; i < len; i++) {
			if (name[i] >= 'A' && name[i] <= 'Z') ext_upper = true;
			else if (name[i] >= 'a' && name[i] <= 'z') ext_lower = true;
		}
		if (ext_upper && ext_lower) {
			if (ntres_out) *ntres_out = 0;
			return true;
		}
		if (ext_lower)
			ntres |= 0x10;
	}

	if (ntres_out)
		*ntres_out = ntres;
	return false;
}

void vfat_name_generate_short(const char *name, size_t len, uint8_t *out) {
	memset(out, ' ', VFAT_SFN_LEN);

	int dot = -1;
	for (size_t i = 0; i < len; i++) {
		if (name[i] == '.')
			dot = (int)i;
	}

	size_t j = 0;
	for (size_t i = 0; i < len && (int)i != dot && j < 8; i++) {
		if (name[i] != ' ' && name[i] != '.')
			out[j++] = (uint8_t)convert_sfn_char(name[i]);
	}

	if (dot > 0) {
		j = 8;
		for (size_t i = (size_t)dot + 1; i < len && j < VFAT_SFN_LEN; i++) {
			if (name[i] != ' ' && name[i] != '.')
				out[j++] = (uint8_t)convert_sfn_char(name[i]);
		}
	}
}

void vfat_name_append_tilde(uint8_t *outname, int n) {
	char suffix[8];
	int slen = 0;
	suffix[slen++] = '~';

	char digits[8];
	int dlen = 0;
	int val = n;
	do {
		digits[dlen++] = (char)('0' + (val % 10));
		val /= 10;
	} while (val > 0 && dlen < 7);

	for (int i = dlen - 1; i >= 0; i--)
		suffix[slen++] = digits[i];

	int base_len = 8;
	while (base_len > 0 && outname[base_len - 1] == ' ')
		base_len--;

	if (base_len + slen > 8)
		base_len = 8 - slen;

	memcpy(outname + base_len, suffix, slen);
}

static int8_t vfat_is_valid_bpb(const uint8_t *sec0) {
	if (sec0[0] != 0xEB && sec0[0] != 0xE9)
		return 0;

	if (sec0[510] != 0x55 || sec0[511] != 0xAA)
		return 0;

	const struct fat_boot_sector *bpb = (const struct fat_boot_sector *)sec0;
	if (bpb->bytesPerSec == 0 || bpb->secPerClus == 0 || bpb->numFATs == 0)
		return 0;

	return 1;
}

static fat_type_t fat_get_type(const uint8_t *sec0, uint32_t *out_total_clusters) {
	const struct fat_boot_sector *bpb = (const struct fat_boot_sector *)sec0;
	const struct fat32_extended_boot_sector *fat32ext =
		(const struct fat32_extended_boot_sector *)(sec0 + sizeof(struct fat_boot_sector));

	if (bpb->bytesPerSec == 0 || bpb->secPerClus == 0)
		return FAT_TYPE_INVALID;

	uint32_t rootDirSectors = ((bpb->rootEntCnt * 32) + (bpb->bytesPerSec - 1)) / bpb->bytesPerSec;
	uint32_t totSec = (bpb->totSec16 != 0) ? bpb->totSec16 : bpb->totSec32;
	uint32_t fatSz = (bpb->FATSz16 != 0) ? bpb->FATSz16 : fat32ext->FATSz32;
	uint32_t nonData = bpb->rsvdSecCnt + (bpb->numFATs * fatSz) + rootDirSectors;

	if (totSec <= nonData || fatSz == 0)
		return FAT_TYPE_INVALID;

	uint32_t dataSec = totSec - nonData;
	uint32_t countOfClusters = dataSec / bpb->secPerClus;

	if (out_total_clusters)
		*out_total_clusters = countOfClusters;

	if (countOfClusters < 4085)
		return FAT_TYPE_12;
	if (countOfClusters < 65525 && bpb->FATSz16 != 0)
		return FAT_TYPE_16;
	return FAT_TYPE_32;
}

static int get_blkdev(const char *source, struct blkdev **out_bdev) {
	struct dentry *s = vfs_walk(source);
	if (IS_ERR(s))
		return PTR_ERR(s);

	struct inode *ino = s->inode;
	if (!ino) {
		dentry_put(s);
		return -EINVAL;
	}

	dev_t devt = ino->dev;
	if (!devt) {
		dentry_put(s);
		return -ENOTBLK;
	}

	dentry_put(s);

	struct blkdev *bdev = blk_lookup(MAJOR(devt), MINOR(devt));
	if (!bdev)
		return -ENOTBLK;

	*out_bdev = bdev;
	return 0;
}

static struct dentry *vfat_mount(const struct file_system_type *self, const char *source, const void *data) {
	(void)data;

	struct blkdev *bdev = NULL;
	int res = get_blkdev(source, &bdev);
	if (res < 0)
		return ERR_PTR(res);

	uint32_t hw_sec = bdev->disk->sec_size;
	if (hw_sec == 0)
		return ERR_PTR(-EIO);

	uint8_t *sec0 = kzalloc(hw_sec < 512 ? 512 : hw_sec);
	if (!sec0)
		return ERR_PTR(-ENOMEM);

	if (blk_read(bdev, 0, 1, sec0) < 0) {
		kfree(sec0);
		return ERR_PTR(-EIO);
	}

	if (!vfat_is_valid_bpb(sec0)) {
		kfree(sec0);
		return ERR_PTR(-EINVAL);
	}

	uint32_t total_clusters = 0;
	fat_type_t fat_type = fat_get_type(sec0, &total_clusters);
	if (fat_type == FAT_TYPE_INVALID) {
		kfree(sec0);
		return ERR_PTR(-EINVAL);
	}

	struct fatfs *fs = kzalloc(sizeof(struct fatfs));
	if (!fs) {
		kfree(sec0);
		return ERR_PTR(-ENOMEM);
	}

	memcpy(&fs->headers, sec0, sizeof(struct fat_header));
	kfree(sec0);

	const struct fat_boot_sector *boot = &fs->headers.boot;
	if (boot->bytesPerSec < 512 || (boot->bytesPerSec & (boot->bytesPerSec - 1)) != 0 ||
	    (boot->secPerClus & (boot->secPerClus - 1)) != 0 ||
	    (boot->bytesPerSec % hw_sec) != 0) {
		kfree(fs);
		return ERR_PTR(-EINVAL);
	}

	fs->type = fat_type;
	fs->bdev = bdev;
	fs->bytes_per_sec = boot->bytesPerSec;
	fs->sec_per_clus = boot->secPerClus;
	fs->sec_ratio = fs->bytes_per_sec / hw_sec;
	fs->clusterSize = fs->bytes_per_sec * fs->sec_per_clus;
	fs->totalClusters = total_clusters;
	fs->next_inode_number = 1;
	spinlock_init(&fs->lock);
	spinlock_init(&fs->fat_cache.lock);

	uint32_t fat_size = (fat_type == FAT_TYPE_32)
		? fs->headers.extended.fat32.FATSz32
		: boot->FATSz16;

	fs->fat_cache.table_start_sector = boot->rsvdSecCnt;
	fs->fat_cache.table_sectors = fat_size;
	fs->fat_cache.table_size_bytes = fat_size * fs->bytes_per_sec;

	if (fat_type == FAT_TYPE_32) {
		fs->rootDirSectors = 0;
		fs->rootSector = 0;
		fs->rootClus = fs->headers.extended.fat32.rootClus;
		fs->firstDataSector = boot->rsvdSecCnt + (boot->numFATs * fat_size);
	} else {
		fs->rootDirSectors = ((boot->rootEntCnt * 32) + (fs->bytes_per_sec - 1)) / fs->bytes_per_sec;
		fs->rootSector = boot->rsvdSecCnt + (boot->numFATs * fat_size);
		fs->rootClus = 0;
		fs->firstDataSector = fs->rootSector + fs->rootDirSectors;
	}

	fs->fat_cache.table.raw = kmalloc(fs->fat_cache.table_size_bytes);
	if (!fs->fat_cache.table.raw) {
		kfree(fs);
		return ERR_PTR(-ENOMEM);
	}

	res = vfat_read_sectors(fs, fs->fat_cache.table_start_sector,
	                        fs->fat_cache.table_sectors, fs->fat_cache.table.raw);
	if (res < 0) {
		kfree(fs->fat_cache.table.raw);
		kfree(fs);
		return ERR_PTR(res);
	}

	if (fat_type == FAT_TYPE_32 && fs->headers.extended.fat32.FSInfo != 0) {
		uint8_t *info_buf = kmalloc(fs->bytes_per_sec);
		if (info_buf) {
			if (vfat_read_sectors(fs, fs->headers.extended.fat32.FSInfo, 1, info_buf) == 0) {
				memcpy(&fs->fsInfo, info_buf, sizeof(fs->fsInfo));
				fs->fsinfo_valid = vfat_fsinfo_valid(&fs->fsInfo);
			}
			kfree(info_buf);
		}
	}

	struct super_block *sb = super_alloc();
	if (!sb) {
		kfree(fs->fat_cache.table.raw);
		kfree(fs);
		return ERR_PTR(-ENOMEM);
	}

	sb->fs_type = self;
	sb->s_op = &vfat_super_ops;
	sb->private_data = fs;
	sb->bdev = bdev;

	struct inode *root_ino = inode_new(sb);
	if (!root_ino) {
		super_destroy(sb);
		kfree(fs->fat_cache.table.raw);
		kfree(fs);
		return ERR_PTR(-ENOMEM);
	}

	struct fat_inode *root_fat = VFAT_I(root_ino);
	root_fat->is_root = true;
	root_fat->attr = VFAT_ATTR_DIRECTORY;
	if (fat_type == FAT_TYPE_32) {
		root_fat->is_fixed_root = false;
		root_fat->start_cluster = fs->rootClus;
	} else {
		root_fat->is_fixed_root = true;
		root_fat->start_cluster = 0;
	}

	root_ino->mode = S_IFDIR | 0755;
	root_ino->i_op = &vfat_iops;
	root_ino->i_fop = &vfat_dir_fops;

	sb->root_inode = root_ino;
	sb->flags |= SB_PIN_BY_NLINK;

	struct dentry *root = d_make_root(root_ino);
	if (!root) {
		inode_destroy(root_ino);
		super_destroy(sb);
		kfree(fs->fat_cache.table.raw);
		kfree(fs);
		return ERR_PTR(-ENOMEM);
	}

	return root;
}

static void vfat_unmount(struct super_block *sb) {
	if (!sb || !sb->private_data)
		return;

	struct fatfs *fs = VFAT_SB(sb);
	vfat_flush_fat(fs);

	if (fs->fat_cache.table.raw) {
		kfree(fs->fat_cache.table.raw);
		fs->fat_cache.table.raw = NULL;
	}

	kfree(fs);
	sb->private_data = NULL;
}

static struct file_system_type vfat_fs = {
	.name = "vfat",
	.mount = vfat_mount,
	.unmount = vfat_unmount,
};

static int vfat_init(void) {
	vfs_register_filesystem(&vfat_fs);
	return OK;
}

fs_initcall(vfat_init);
