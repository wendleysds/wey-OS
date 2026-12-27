#include <fs/vfs.h>
#include <mm/kheap.h>
#include <def/errno.h>
#include <lib/string.h>
#include <uapi/dirent.h>
#include <uapi/sys/stat.h>

#include "vfatfs_internal.h"

/*
 * Caller must hold fat_dir->rw_lock (read or write).
 */
int vfat_dir_walk(struct fatfs *fs, struct fat_inode *fat_dir,
                  bool skip_dots, vfat_dir_cb_t cb, void *data) {
	uint8_t *sec_buf = kmalloc(fs->bytes_per_sec);
	if (!sec_buf)
		return -ENOMEM;

	char lfn_buf[VFAT_MAX_NAME + 1];
	struct vfat_dir_slot lfn_slots[VFAT_MAX_LFN_ENTRIES];
	uint8_t lfn_slot_count = 0;
	uint8_t lfn_len = 0;
	uint8_t lfn_chksum = 0;
	bool lfn_active = false;

	uint32_t entries_per_sec = fs->bytes_per_sec / VFAT_DIRENT_SIZE;
	uint32_t current_cluster = fat_dir->start_cluster;
	uint32_t sector_idx = 0;
	int ret = 0;

	for (;;) {
		uint32_t lba;
		uint32_t sec_count;

		if (fat_dir->is_fixed_root) {
			if (sector_idx >= fs->rootDirSectors)
				break;
			lba = fs->rootSector + sector_idx;
			sec_count = 1;
			sector_idx++;
		} else {
			if (current_cluster < 2 || vfat_is_eof(fs, current_cluster))
				break;
			lba = vfat_cluster_to_lba(fs, current_cluster);
			sec_count = fs->sec_per_clus;
		}

		for (uint32_t s = 0; s < sec_count; s++) {
			ret = vfat_read_sectors(fs, lba + s, 1, sec_buf);
			if (ret < 0)
				goto out;

			for (uint32_t i = 0; i < entries_per_sec; i++) {
				uint32_t off = i * VFAT_DIRENT_SIZE;
				struct fat_legacy_entry *entry = (struct fat_legacy_entry *)(sec_buf + off);

				if (entry->name[0] == 0x00) {
					ret = 0;
					goto out;
				}

				if (entry->name[0] == 0xE5) {
					lfn_active = false;
					lfn_slot_count = 0;
					continue;
				}

				if ((entry->attr & VFAT_ATTR_LONG_NAME_MASK) == VFAT_ATTR_LONG_NAME) {
					struct fat_long_entry *lentry = (struct fat_long_entry *)entry;
					if (lentry->ord & 0x40) {
						memset(lfn_buf, 0, sizeof(lfn_buf));
						lfn_len = 0;
						lfn_slot_count = 0;
						lfn_chksum = lentry->chksum;
						lfn_active = true;
					} else if (!lfn_active || lentry->chksum != lfn_chksum) {
						lfn_active = false;
						lfn_slot_count = 0;
						continue;
					}
					if (lfn_slot_count < VFAT_MAX_LFN_ENTRIES) {
						lfn_slots[lfn_slot_count].lba = lba + s;
						lfn_slots[lfn_slot_count].off = off;
						lfn_slot_count++;
					}
					vfat_lfn_parse_entry(lentry, lfn_buf, &lfn_len);
					continue;
				}

				if (entry->attr & VFAT_ATTR_VOLUME_ID) {
					lfn_active = false;
					lfn_slot_count = 0;
					continue;
				}

				if (skip_dots && vfat_is_dot_or_dotdot(entry->name)) {
					lfn_active = false;
					lfn_slot_count = 0;
					continue;
				}

				char sfn_buf[16];
				const char *name;
				size_t name_len;

				bool has_valid_lfn =
					lfn_active &&
					vfat_lfn_checksum(entry->name) == lfn_chksum &&
					lfn_buf[0] != '\0';

				if (has_valid_lfn) {
					name = lfn_buf;
					name_len = strnlen(lfn_buf, VFAT_MAX_NAME);
				} else {
					vfat_sfn_to_name(entry->name, entry->NTRes, sfn_buf);
					name = sfn_buf;
					name_len = strlen(sfn_buf);
				}

				struct vfat_dir_entry_info info = {
					.entry = entry,
					.name = name,
					.name_len = name_len,
					.dir_sector = lba + s,
					.dir_offset = off,
					.entries_per_sec = entries_per_sec,
					.entry_index = i,
					.lfn_slots = has_valid_lfn ? lfn_slots : NULL,
					.lfn_slot_count = has_valid_lfn ? lfn_slot_count : 0,
				};

				lfn_active = false;
				lfn_slot_count = 0;

				ret = cb(&info, data);
				if (ret != 0)
					goto out;
			}
		}

		if (!fat_dir->is_fixed_root)
			current_cluster = vfat_next_cluster(fs, current_cluster);
	}

out:
	kfree(sec_buf);
	return ret;
}

struct vfat_iterate_ctx {
	struct dir_context *ctx;
	off_t idx;
};

static int vfat_iterate_cb(const struct vfat_dir_entry_info *info, void *data) {
	struct vfat_iterate_ctx *ictx = data;

	if (ictx->idx >= ictx->ctx->pos) {
		char dt = (info->entry->attr & VFAT_ATTR_DIRECTORY) ? WEY_DT_DIR : WEY_DT_REG;
		ino_t ino = vfat_entry_first_cluster(info->entry);
		if (ino == 0)
			ino = (ino_t)info->dir_sector * info->entries_per_sec + info->entry_index + 1;

		if (dir_emit(ictx->ctx, info->name, info->name_len, ino, dt) != 0)
			return 1;

		ictx->ctx->pos++;
	}

	ictx->idx++;
	return 0;
}

static int vfat_dir_iterate(struct file *file, struct dir_context *ctx) {
	struct inode *dir = file->inode;
	struct fat_inode *fat_dir = VFAT_I(dir);
	struct fatfs *fs = VFAT_SB(dir->i_sb);

	if (!dir_emit_dots(file, ctx))
		return 0;

	struct vfat_iterate_ctx ictx = {
		.ctx = ctx,
		.idx = 2,
	};

	down_read(&fat_dir->rw_lock);
	int ret = vfat_dir_walk(fs, fat_dir, true, vfat_iterate_cb, &ictx);
	up_read(&fat_dir->rw_lock);

	return ret < 0 ? ret : 0;
}

static off_t vfat_dir_lseek(struct file *file, off_t offset, int whence) {
	off_t new_pos;

	switch (whence) {
		case SEEK_SET:
			new_pos = offset;
			break;
		case SEEK_CUR:
			new_pos = file->pos + offset;
			break;
		default:
			return -EINVAL;
	}

	if (new_pos < 0)
		return -EINVAL;

	file->pos = new_pos;
	return new_pos;
}

const struct file_operations vfat_dir_fops = {
	.lseek = vfat_dir_lseek,
	.iterate = vfat_dir_iterate,
};
