#include <fs/vfs.h>
#include <fs/dcache.h>
#include <mm/kheap.h>
#include <lib/string.h>
#include <def/errno.h>
#include <uapi/sys/stat.h>

#include "vfatfs_internal.h"

struct vfat_dir_hit {
	struct fat_legacy_entry entry;
	uint32_t dir_sector;
	uint32_t dir_offset;
	struct vfat_dir_slot lfn_slots[VFAT_MAX_LFN_ENTRIES];
	uint8_t lfn_slot_count;
};

struct vfat_find_ctx {
	const struct qstr *target;
	struct vfat_dir_hit *hit;
};

static int vfat_find_cb(const struct vfat_dir_entry_info *info, void *data) {
	struct vfat_find_ctx *fctx = data;
	bool matched = false;

	if (info->name_len == fctx->target->len &&
	    vfat_name_cmp_ci(info->name, fctx->target->name, fctx->target->len) == 0) {
		matched = true;
	} else {
		/* Also allow matching against uppercase SFN regardless of NTRes casing */
		char sfn_buf[16];
		vfat_sfn_to_name(info->entry->name, 0, sfn_buf);
		size_t sfn_len = strlen(sfn_buf);
		if (sfn_len == fctx->target->len &&
		    vfat_name_cmp_ci(sfn_buf, fctx->target->name, fctx->target->len) == 0) {
			matched = true;
		}
	}

	if (matched) {
		if (fctx->hit) {
			fctx->hit->entry = *info->entry;
			fctx->hit->dir_sector = info->dir_sector;
			fctx->hit->dir_offset = info->dir_offset;
			fctx->hit->lfn_slot_count = info->lfn_slot_count;
			if (info->lfn_slot_count > 0 && info->lfn_slots) {
				memcpy(
					fctx->hit->lfn_slots,
					info->lfn_slots,
				    info->lfn_slot_count * sizeof(struct vfat_dir_slot)
				);
			}
		}
		return 1;
	}

	return 0;
}

static int vfat_find_entry_locked(
	struct fatfs *fs,
	struct fat_inode *fat_dir,
    const struct qstr *target,
	struct vfat_dir_hit *hit
) {
	struct vfat_find_ctx fctx = {
		.target = target,
		.hit = hit,
	};
	return vfat_dir_walk(fs, fat_dir, false, vfat_find_cb, &fctx);
}

struct vfat_create_scan_ctx {
	const struct qstr *target;
	const uint8_t *sfn;
	bool name_exists;
	bool sfn_collision;
};

static int vfat_create_scan_cb(const struct vfat_dir_entry_info *info, void *data) {
	struct vfat_create_scan_ctx *sctx = data;

	if (info->name_len == sctx->target->len &&
	    vfat_name_cmp_ci(info->name, sctx->target->name, sctx->target->len) == 0) {
		sctx->name_exists = true;
		return 1;
	}

	if (memcmp(info->entry->name, sctx->sfn, VFAT_SFN_LEN) == 0)
		sctx->sfn_collision = true;

	return 0;
}

struct vfat_sfn_ctx {
	const uint8_t *sfn;
};

static int vfat_sfn_cb(const struct vfat_dir_entry_info *info, void *data) {
	struct vfat_sfn_ctx *ctx = data;
	return (memcmp(info->entry->name, ctx->sfn, VFAT_SFN_LEN) == 0) ? 1 : 0;
}

static int vfat_nonempty_cb(const struct vfat_dir_entry_info *info, void *data) {
	(void)info;
	(void)data;
	return 1;
}

static int vfat_is_dir_empty(struct fatfs *fs, uint32_t start_cluster) {
	if (start_cluster < 2 || vfat_is_eof(fs, start_cluster))
		return 1;

	struct fat_inode tmp_dir = {
		.start_cluster = start_cluster,
		.is_fixed_root = false,
	};

	int ret = vfat_dir_walk(fs, &tmp_dir, true, vfat_nonempty_cb, NULL);
	if (ret < 0)
		return ret;
	return (ret == 0) ? 1 : 0;
}

/*
 * Find `needed` contiguous free 32-byte directory entry slots (0x00 or 0xE5),
 * spanning sector/cluster boundaries and growing the directory cluster chain if
 * needed (except for fixed FAT12/16 root).
 */
static int vfat_find_free_slots_locked(
	struct fatfs *fs,
	struct fat_inode *fat_dir,
    uint32_t needed,
	struct vfat_dir_slot *slots
) {
	uint8_t *sec_buf = kmalloc(fs->bytes_per_sec);
	if (!sec_buf)
		return -ENOMEM;

	uint32_t entries_per_sec = fs->bytes_per_sec / VFAT_DIRENT_SIZE;
	uint32_t current_cluster = fat_dir->start_cluster;
	uint32_t prev_cluster = 0;
	uint32_t sector_idx = 0;
	uint32_t found = 0;
	bool saw_end = false;

	for (;;) {
		uint32_t lba;
		uint32_t sec_count;

		if (fat_dir->is_fixed_root) {
			if (sector_idx >= fs->rootDirSectors) {
				kfree(sec_buf);
				return -ENOSPC;
			}
			lba = fs->rootSector + sector_idx;
			sec_count = 1;
			sector_idx++;
		} else {
			if (current_cluster < 2 || vfat_is_eof(fs, current_cluster)) {
				uint32_t new_clus = vfat_append_cluster(fs, prev_cluster);
				if (new_clus == FAT_INVAL) {
					kfree(sec_buf);
					return -ENOSPC;
				}
				int zr = vfat_zero_cluster(fs, new_clus);
				if (zr < 0) {
					kfree(sec_buf);
					return zr;
				}
				if (prev_cluster == 0) {
					fat_dir->start_cluster = new_clus;
					vfat_update_dir_entry(fs, fat_dir);
				}
				current_cluster = new_clus;
				saw_end = true;
			}
			lba = vfat_cluster_to_lba(fs, current_cluster);
			sec_count = fs->sec_per_clus;
		}

		for (uint32_t s = 0; s < sec_count; s++) {
			if (!saw_end) {
				int r = vfat_read_sectors(fs, lba + s, 1, sec_buf);
				if (r < 0) {
					kfree(sec_buf);
					return r;
				}
			}

			for (uint32_t i = 0; i < entries_per_sec; i++) {
				uint32_t off = i * VFAT_DIRENT_SIZE;
				if (saw_end || sec_buf[off] == 0x00 || sec_buf[off] == 0xE5) {
					if (!saw_end && sec_buf[off] == 0x00)
						saw_end = true;
					slots[found].lba = lba + s;
					slots[found].off = off;
					found++;
					if (found == needed) {
						kfree(sec_buf);
						return 0;
					}
				} else {
					found = 0;
				}
			}
		}

		if (!fat_dir->is_fixed_root) {
			prev_cluster = current_cluster;
			current_cluster = vfat_next_cluster(fs, current_cluster);
		}
	}
}

/*
 * Write an array of 32-byte directory entries into `slots`, caching the
 * currently loaded sector so contiguous entries in the same sector only incur
 * a single read/write cycle.
 */
static int vfat_write_dir_slots(struct fatfs *fs, const struct vfat_dir_slot *slots,
                                const uint8_t (*entries)[VFAT_DIRENT_SIZE], uint32_t count) {
	uint8_t *sec_buf = kmalloc(fs->bytes_per_sec);
	if (!sec_buf)
		return -ENOMEM;

	uint32_t cur_lba = 0;
	bool loaded = false;
	bool dirty = false;
	int ret = 0;

	for (uint32_t i = 0; i < count; i++) {
		if (!loaded || slots[i].lba != cur_lba) {
			if (dirty) {
				ret = vfat_write_sectors(fs, cur_lba, 1, sec_buf);
				if (ret < 0)
					goto out;
				dirty = false;
			}
			cur_lba = slots[i].lba;
			ret = vfat_read_sectors(fs, cur_lba, 1, sec_buf);
			if (ret < 0)
				goto out;
			loaded = true;
		}

		memcpy(sec_buf + slots[i].off, entries[i], VFAT_DIRENT_SIZE);
		dirty = true;
	}

	if (dirty)
		ret = vfat_write_sectors(fs, cur_lba, 1, sec_buf);

out:
	kfree(sec_buf);
	return ret;
}

static int vfat_mark_slots_deleted(struct fatfs *fs, const struct vfat_dir_slot *slots,
                                   uint32_t count) {
	uint8_t *sec_buf = kmalloc(fs->bytes_per_sec);
	if (!sec_buf)
		return -ENOMEM;

	uint32_t cur_lba = 0;
	bool loaded = false;
	bool dirty = false;
	int ret = 0;

	for (uint32_t i = 0; i < count; i++) {
		if (!loaded || slots[i].lba != cur_lba) {
			if (dirty) {
				ret = vfat_write_sectors(fs, cur_lba, 1, sec_buf);
				if (ret < 0)
					goto out;
				dirty = false;
			}
			cur_lba = slots[i].lba;
			ret = vfat_read_sectors(fs, cur_lba, 1, sec_buf);
			if (ret < 0)
				goto out;
			loaded = true;
		}

		sec_buf[slots[i].off] = 0xE5;
		dirty = true;
	}

	if (dirty)
		ret = vfat_write_sectors(fs, cur_lba, 1, sec_buf);

out:
	kfree(sec_buf);
	return ret;
}

static struct inode *vfat_build_inode(struct super_block *sb, const struct vfat_dir_hit *hit) {
	struct inode *inode = inode_new(sb);
	if (!inode)
		return ERR_PTR(-ENOMEM);

	struct fat_inode *fat_ino = VFAT_I(inode);
	const struct fat_legacy_entry *e = &hit->entry;

	fat_ino->start_cluster = vfat_entry_first_cluster(e);
	fat_ino->attr = e->attr;
	fat_ino->is_root = false;
	fat_ino->is_fixed_root = false;
	fat_ino->dir_sector = hit->dir_sector;
	fat_ino->dir_offset = hit->dir_offset;

	inode->i_op = &vfat_iops;
	if (e->attr & VFAT_ATTR_DIRECTORY) {
		inode->mode = S_IFDIR | ((e->attr & VFAT_ATTR_READ_ONLY) ? 0555 : 0755);
		inode->i_fop = &vfat_dir_fops;
		inode->size = 0;
	} else {
		inode->mode = S_IFREG | ((e->attr & VFAT_ATTR_READ_ONLY) ? 0444 : 0644);
		inode->i_fop = &vfat_file_fops;
		inode->size = (off_t)e->fileSize;
	}

	return inode;
}

static struct inode *vfat_lookup(struct inode *dir, struct dentry *dentry) {
	struct fat_inode *fat_dir = VFAT_I(dir);
	struct fatfs *fs = VFAT_SB(dir->i_sb);

	if (!(fat_dir->attr & VFAT_ATTR_DIRECTORY))
		return ERR_PTR(-ENOTDIR);

	struct vfat_dir_hit hit;
	down_read(&fat_dir->rw_lock);
	int res = vfat_find_entry_locked(fs, fat_dir, &dentry->name, &hit);
	up_read(&fat_dir->rw_lock);

	if (res < 0)
		return ERR_PTR(res);
	if (res == 0)
		return NULL; /* Not found (negative lookup) */

	return vfat_build_inode(dir->i_sb, &hit);
}

static int vfat_create_entry(struct inode *dir, struct dentry *dentry, uint8_t attr) {
	struct fat_inode *fat_dir = VFAT_I(dir);
	struct fatfs *fs = VFAT_SB(dir->i_sb);
	const char *name = dentry->name.name;
	size_t name_len = dentry->name.len;

	if (!(fat_dir->attr & VFAT_ATTR_DIRECTORY))
		return -ENOTDIR;

	if (name_len == 0)
		return -EINVAL;
	if (name_len > VFAT_MAX_NAME)
		return -ENAMETOOLONG;

	uint8_t base_sfn[VFAT_SFN_LEN];
	uint8_t sfn[VFAT_SFN_LEN];
	uint8_t ntres = 0;

	bool need_lfn = vfat_name_needs_lfn(name, name_len, &ntres);
	vfat_name_generate_short(name, name_len, base_sfn);
	memcpy(sfn, base_sfn, VFAT_SFN_LEN);

	down_write(&fat_dir->rw_lock);

	/* Single-pass check for duplicate name and initial SFN collision */
	struct vfat_create_scan_ctx sctx = {
		.target = &dentry->name,
		.sfn = sfn,
		.name_exists = false,
		.sfn_collision = false,
	};

	int scan_ret = vfat_dir_walk(fs, fat_dir, false, vfat_create_scan_cb, &sctx);
	if (scan_ret < 0) {
		up_write(&fat_dir->rw_lock);
		return scan_ret;
	}

	if (sctx.name_exists) {
		up_write(&fat_dir->rw_lock);
		return -EEXIST;
	}

	if (sctx.sfn_collision) {
		/* Preserve the original name in LFN when SFN gets a ~N suffix */
		need_lfn = true;
		ntres = 0;

		struct vfat_sfn_ctx rctx = { .sfn = sfn };
		int collision = 0;
		do {
			collision++;
			if (collision > 9999) {
				up_write(&fat_dir->rw_lock);
				return -EEXIST;
			}
			memcpy(sfn, base_sfn, VFAT_SFN_LEN);
			vfat_name_append_tilde(sfn, collision);
		} while (vfat_dir_walk(fs, fat_dir, false, vfat_sfn_cb, &rctx) > 0);
	}

	uint32_t new_cluster = 0;
	if (attr & VFAT_ATTR_DIRECTORY) {
		new_cluster = vfat_alloc_cluster(fs);
		if (new_cluster == FAT_INVAL) {
			up_write(&fat_dir->rw_lock);
			return -ENOSPC;
		}

		int zr = vfat_zero_cluster(fs, new_cluster);
		if (zr < 0) {
			vfat_free_chain(fs, new_cluster);
			up_write(&fat_dir->rw_lock);
			return zr;
		}

		uint8_t *sec_buf = kzalloc(fs->bytes_per_sec);
		if (!sec_buf) {
			vfat_free_chain(fs, new_cluster);
			up_write(&fat_dir->rw_lock);
			return -ENOMEM;
		}

		struct fat_legacy_entry *dot = (struct fat_legacy_entry *)sec_buf;
		memcpy(dot->name, ".          ", VFAT_SFN_LEN);
		dot->attr = VFAT_ATTR_DIRECTORY;
		vfat_entry_set_cluster(dot, new_cluster);

		struct fat_legacy_entry *dotdot = dot + 1;
		memcpy(dotdot->name, "..         ", VFAT_SFN_LEN);
		dotdot->attr = VFAT_ATTR_DIRECTORY;

		/* Per FAT spec, '..' pointing to root directory uses cluster 0 */
		vfat_entry_set_cluster(dotdot, fat_dir->is_root ? 0 : fat_dir->start_cluster);

		int wr = vfat_write_sectors(fs, vfat_cluster_to_lba(fs, new_cluster), 1, sec_buf);
		kfree(sec_buf);
		if (wr < 0) {
			vfat_free_chain(fs, new_cluster);
			up_write(&fat_dir->rw_lock);
			return wr;
		}
	}

	uint32_t num_lfn = need_lfn
		? (uint32_t)((name_len + VFAT_LFN_CHARS_PER_ENTRY - 1) / VFAT_LFN_CHARS_PER_ENTRY)
		: 0;

	uint32_t total_slots = num_lfn + 1;

	struct vfat_dir_slot slots[VFAT_MAX_LFN_ENTRIES + 1];
	uint8_t entries[VFAT_MAX_LFN_ENTRIES + 1][VFAT_DIRENT_SIZE];

	int sr = vfat_find_free_slots_locked(fs, fat_dir, total_slots, slots);
	if (sr < 0) {
		if (new_cluster >= 2)
			vfat_free_chain(fs, new_cluster);
		up_write(&fat_dir->rw_lock);
		return sr;
	}

	if (need_lfn) {
		uint8_t chksum = vfat_lfn_checksum(sfn);
		for (uint32_t i = 0; i < num_lfn; i++) {
			uint8_t seq = (uint8_t)(num_lfn - i);
			bool is_last = (i == 0);
			vfat_lfn_fill_entry(
				(struct fat_long_entry *)entries[i],
				name,
				name_len,
				seq,
				is_last,
				chksum
			);
		}
	}

	struct fat_legacy_entry *sfn_entry = (struct fat_legacy_entry *)entries[num_lfn];
	memset(sfn_entry, 0, sizeof(*sfn_entry));
	memcpy(sfn_entry->name, sfn, VFAT_SFN_LEN);
	sfn_entry->attr = attr;
	sfn_entry->NTRes = ntres;
	vfat_entry_set_cluster(sfn_entry, new_cluster);
	sfn_entry->fileSize = 0;

	int ret = vfat_write_dir_slots(fs, slots, entries, total_slots);
	if (ret < 0 && new_cluster >= 2)
		vfat_free_chain(fs, new_cluster);

	up_write(&fat_dir->rw_lock);

	if (ret == 0)
		ret = vfat_flush_fat(fs);

	return ret;
}

static int vfat_create(struct inode *dir, struct dentry *dentry, umode_t mode) {
	if (S_ISDIR(mode)) return -EINVAL;
	return vfat_create_entry(dir, dentry, VFAT_ATTR_ARCHIVE);
}

static int vfat_mkdir(struct inode *dir, struct dentry *dentry, umode_t mode) {
	(void)mode;
	return vfat_create_entry(dir, dentry, VFAT_ATTR_DIRECTORY);
}

static int vfat_remove_entry(struct inode *dir, struct dentry *dentry, bool expect_dir) {
	struct fat_inode *fat_dir = VFAT_I(dir);
	struct fatfs *fs = VFAT_SB(dir->i_sb);

	if (!(fat_dir->attr & VFAT_ATTR_DIRECTORY))
		return -ENOTDIR;

	down_write(&fat_dir->rw_lock);

	struct vfat_dir_hit hit;
	int res = vfat_find_entry_locked(fs, fat_dir, &dentry->name, &hit);
	if (res < 0) {
		up_write(&fat_dir->rw_lock);
		return res;
	}
	if (res == 0) {
		up_write(&fat_dir->rw_lock);
		return -ENOENT;
	}

	bool is_dir = (hit.entry.attr & VFAT_ATTR_DIRECTORY) != 0;
	if (expect_dir && !is_dir) {
		up_write(&fat_dir->rw_lock);
		return -ENOTDIR;
	}
	if (!expect_dir && is_dir) {
		up_write(&fat_dir->rw_lock);
		return -EISDIR;
	}

	uint32_t first_cluster = vfat_entry_first_cluster(&hit.entry);
	if (is_dir) {
		int empty = vfat_is_dir_empty(fs, first_cluster);
		if (empty < 0) {
			up_write(&fat_dir->rw_lock);
			return empty;
		}
		if (!empty) {
			up_write(&fat_dir->rw_lock);
			return -ENOTEMPTY;
		}
	}

	struct vfat_dir_slot del_slots[VFAT_MAX_LFN_ENTRIES + 1];
	uint32_t del_count = 0;

	for (uint8_t i = 0; i < hit.lfn_slot_count; i++)
		del_slots[del_count++] = hit.lfn_slots[i];

	del_slots[del_count].lba = hit.dir_sector;
	del_slots[del_count].off = hit.dir_offset;
	del_count++;

	int ret = vfat_mark_slots_deleted(fs, del_slots, del_count);

	if (ret == 0 && first_cluster >= 2)
		vfat_free_chain(fs, first_cluster);

	up_write(&fat_dir->rw_lock);

	if (ret == 0)
		ret = vfat_flush_fat(fs);

	return ret;
}

static int vfat_unlink(struct inode *dir, struct dentry *dentry) {
	return vfat_remove_entry(dir, dentry, false);
}

static int vfat_rmdir(struct inode *dir, struct dentry *dentry) {
	return vfat_remove_entry(dir, dentry, true);
}

int vfat_do_truncate(struct inode *inode, off_t new_size) {
	if (new_size < 0)
		return -EINVAL;

	if (S_ISDIR(inode->mode))
		return -EISDIR;

	struct fat_inode *fat_ino = VFAT_I(inode);
	struct fatfs *fs = VFAT_SB(inode->i_sb);

	if (fat_ino->attr & VFAT_ATTR_READ_ONLY)
		return -EACCES;

	down_write(&fat_ino->rw_lock);

	off_t old_size = inode->size;
	if (new_size == old_size) {
		up_write(&fat_ino->rw_lock);
		return 0;
	}

	if (new_size == 0) {
		if (fat_ino->start_cluster >= 2) {
			vfat_free_chain(fs, fat_ino->start_cluster);
			fat_ino->start_cluster = 0;
		}
	} else if (new_size < old_size && fat_ino->start_cluster >= 2) {
		uint32_t keep = (uint32_t)((new_size + fs->clusterSize - 1) / fs->clusterSize);
		uint32_t clus = fat_ino->start_cluster;
		for (uint32_t i = 1; i < keep && clus >= 2 && !vfat_is_eof(fs, clus); i++) {
			clus = vfat_next_cluster(fs, clus);
		}
		if (clus >= 2 && !vfat_is_eof(fs, clus)) {
			uint32_t next = vfat_next_cluster(fs, clus);
			vfat_set_fat_entry(fs, clus, vfat_get_eof(fs));
			if (next >= 2 && !vfat_is_eof(fs, next))
				vfat_free_chain(fs, next);
		}
	}

	inode->size = new_size;
	int ret = vfat_update_dir_entry(fs, fat_ino);
	up_write(&fat_ino->rw_lock);

	if (ret == 0)
		ret = vfat_flush_fat(fs);

	return ret;
}

static int vfat_setattr(struct inode *ino, struct iattr *attr) {
	if (attr->valid & ATTR_SIZE) {
		int ret = vfat_do_truncate(ino, attr->size);
		if (ret < 0)
			return ret;
	}

	if (attr->valid & ATTR_ATIME)
		ino->atime = attr->atim.tv_sec;
	if (attr->valid & ATTR_MTIME)
		ino->mtime = attr->mtim.tv_sec;
	if (attr->valid & ATTR_CTIME)
		ino->ctime = attr->ctim.tv_sec;

	return OK;
}

const struct inode_operations vfat_iops = {
	.lookup = vfat_lookup,
	.create = vfat_create,
	.unlink = vfat_unlink,
	.mkdir = vfat_mkdir,
	.rmdir = vfat_rmdir,
	.setattr = vfat_setattr,
};
