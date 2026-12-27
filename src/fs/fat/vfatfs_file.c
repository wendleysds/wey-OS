#include <fs/vfs.h>
#include <mm/kheap.h>
#include <def/errno.h>
#include <lib/string.h>
#include <uapi/sys/stat.h>

#include "vfatfs_internal.h"

static uint32_t vfat_walk_clusters(struct fatfs *fs, uint32_t start, uint32_t index) {
	uint32_t clus = start;
	for (uint32_t i = 0; i < index; i++) {
		if (clus < 2 || vfat_is_eof(fs, clus))
			return FAT_INVAL;
		clus = vfat_next_cluster(fs, clus);
	}
	if (clus < 2 || vfat_is_eof(fs, clus))
		return FAT_INVAL;
	return clus;
}

static int vfat_step_cluster(struct fatfs *fs, uint32_t *cluster, bool is_write) {
	uint32_t next = vfat_next_cluster(fs, *cluster);
	if (next < 2 || vfat_is_eof(fs, next)) {
		if (!is_write)
			return -EIO;

		next = vfat_append_cluster(fs, *cluster);
		if (next == FAT_INVAL)
			return -ENOSPC;

		int zr = vfat_zero_cluster(fs, next);
		if (zr < 0) {
			vfat_set_fat_entry(fs, *cluster, vfat_get_eof(fs));
			vfat_free_chain(fs, next);
			return zr;
		}
	}
	*cluster = next;
	return 0;
}

static int vfat_transfer_loop(
	struct fatfs *fs, uint32_t start_cluster,
	void *rd_buf, const void *wr_buf,
	size_t count, size_t *cursor, size_t orig_size,
	bool is_write, size_t *out_total
) {
	uint32_t cluster = start_cluster;
	uint8_t *sec_buf = NULL;
	uint8_t *out_bytes = (uint8_t *)rd_buf;
	const uint8_t *in_bytes = (const uint8_t *)wr_buf;
	size_t total = 0;
	int err = 0;

	while (total < count) {
		uint32_t off_in_clus = (uint32_t)(*cursor % fs->clusterSize);
		uint32_t sec_in_clus = off_in_clus / fs->bytes_per_sec;
		uint32_t off_in_sec = off_in_clus % fs->bytes_per_sec;
		uint32_t lba = vfat_cluster_to_lba(fs, cluster) + sec_in_clus;
		size_t remaining = count - total;
		size_t done = 0;

		if (off_in_sec == 0 && remaining >= fs->bytes_per_sec) {
			uint32_t secs_left = fs->sec_per_clus - sec_in_clus;
			uint32_t full_secs = (uint32_t)(remaining / fs->bytes_per_sec);
			if (full_secs > secs_left)
				full_secs = secs_left;

			err = is_write
				? vfat_write_sectors(fs, lba, full_secs, in_bytes + total)
				: vfat_read_sectors(fs, lba, full_secs, out_bytes + total);

			if (err < 0)
				break;

			done = (size_t)full_secs * fs->bytes_per_sec;
		} else {
			if (!sec_buf) {
				sec_buf = kmalloc(fs->bytes_per_sec);
				if (!sec_buf) {
					err = -ENOMEM;
					break;
				}
			}

			size_t left_in_sec = fs->bytes_per_sec - off_in_sec;
			size_t to_copy = remaining < left_in_sec ? remaining : left_in_sec;

			if (is_write) {
				if (*cursor < orig_size || off_in_sec > 0) {
					err = vfat_read_sectors(fs, lba, 1, sec_buf);
					if (err < 0)
						break;
				} else {
					memset(sec_buf, 0, fs->bytes_per_sec);
				}

				memcpy(sec_buf + off_in_sec, in_bytes + total, to_copy);
				err = vfat_write_sectors(fs, lba, 1, sec_buf);
				if (err < 0)
					break;
			} else {
				err = vfat_read_sectors(fs, lba, 1, sec_buf);
				if (err < 0)
					break;
				memcpy(out_bytes + total, sec_buf + off_in_sec, to_copy);
			}

			done = to_copy;
		}

		total += done;
		*cursor += done;

		if (total < count && (*cursor % fs->clusterSize) == 0) {
			err = vfat_step_cluster(fs, &cluster, is_write);
			if (err < 0) {
				if (!is_write && err == -EIO)
					err = 0;
				break;
			}
		}
	}

	kfree(sec_buf);
	*out_total = total;
	return err;
}

static ssize_t vfat_validate_io(struct inode *inode, size_t count, off_t offset, bool is_write) {
	if (S_ISDIR(inode->mode))
		return -EISDIR;
	if (is_write && (VFAT_I(inode)->attr & VFAT_ATTR_READ_ONLY))
		return -EACCES;
	if (count == 0)
		return 0;
	if (offset < 0)
		return -EINVAL;

	return 1;
}

static ssize_t vfat_file_read(struct file *file, void *buffer, size_t count, off_t *offset) {
	struct inode *inode = file->inode;
	struct fat_inode *fat_ino = VFAT_I(inode);
	struct fatfs *fs = VFAT_SB(inode->i_sb);

	ssize_t valid = vfat_validate_io(inode, count, *offset, false);
	if (valid <= 0)
		return valid;

	down_read(&fat_ino->rw_lock);

	if (*offset >= inode->size || fat_ino->start_cluster < 2) {
		up_read(&fat_ino->rw_lock);
		return 0;
	}

	size_t cursor = (size_t)*offset;
	size_t orig_size = (size_t)inode->size;
	size_t avail = orig_size - cursor;
	if (count > avail)
		count = avail;

	uint32_t clus_idx = (uint32_t)(cursor / fs->clusterSize);
	uint32_t cluster = vfat_walk_clusters(fs, fat_ino->start_cluster, clus_idx);
	if (cluster == FAT_INVAL) {
		up_read(&fat_ino->rw_lock);
		return 0;
	}

	size_t total = 0;
	int err = vfat_transfer_loop(fs, cluster, buffer, NULL, count, &cursor, orig_size, false, &total);

	up_read(&fat_ino->rw_lock);

	if (total == 0 && err < 0)
		return err;

	*offset = (off_t)cursor;
	return (ssize_t)total;
}

static ssize_t vfat_file_write(struct file *file, const void *buffer, size_t count, off_t *offset) {
	struct inode *inode = file->inode;
	struct fat_inode *fat_ino = VFAT_I(inode);
	struct fatfs *fs = VFAT_SB(inode->i_sb);

	ssize_t valid = vfat_validate_io(inode, count, *offset, true);
	if (valid <= 0)
		return valid;

	down_write(&fat_ino->rw_lock);

	size_t cursor = (size_t)*offset;
	size_t orig_size = (size_t)inode->size;
	uint32_t target_clus_idx = (uint32_t)(cursor / fs->clusterSize);
	bool entry_dirty = false;
	int err = 0;

	uint32_t cluster = fat_ino->start_cluster;
	if (cluster < 2) {
		cluster = vfat_alloc_cluster(fs);
		if (cluster == FAT_INVAL) {
			up_write(&fat_ino->rw_lock);
			return -ENOSPC;
		}
		int zr = vfat_zero_cluster(fs, cluster);
		if (zr < 0) {
			vfat_free_chain(fs, cluster);
			up_write(&fat_ino->rw_lock);
			return zr;
		}
		fat_ino->start_cluster = cluster;
		entry_dirty = true;
	}

	for (uint32_t cur_idx = 0; cur_idx < target_clus_idx; cur_idx++) {
		err = vfat_step_cluster(fs, &cluster, true);
		if (err < 0) {
			if (entry_dirty)
				vfat_update_dir_entry(fs, fat_ino);
			up_write(&fat_ino->rw_lock);
			vfat_flush_fat(fs);
			return err;
		}
	}

	size_t total = 0;
	err = vfat_transfer_loop(fs, cluster, NULL, buffer, count, &cursor, orig_size, true, &total);

	if ((off_t)cursor > inode->size) {
		inode->size = (off_t)cursor;
		entry_dirty = true;
	}

	int upd_err = entry_dirty ? vfat_update_dir_entry(fs, fat_ino) : 0;
	up_write(&fat_ino->rw_lock);

	int flush_err = vfat_flush_fat(fs);

	if (total == 0) {
		if (err < 0) return err;
		if (upd_err < 0) return upd_err;
		if (flush_err < 0) return flush_err;
	}

	*offset = (off_t)cursor;
	return (ssize_t)total;
}

static off_t vfat_file_lseek(struct file *file, off_t offset, int whence) {
	off_t filesize = file->inode->size;
	off_t target;

	switch (whence) {
		case SEEK_SET:
			target = offset;
			break;
		case SEEK_CUR:
			target = file->pos + offset;
			break;
		case SEEK_END:
			target = filesize + offset;
			break;
		default:
			return -EINVAL;
	}

	if (target < 0)
		return -EINVAL;

	file->pos = target;
	return target;
}

const struct file_operations vfat_file_fops = {
	.read = vfat_file_read,
	.write = vfat_file_write,
	.lseek = vfat_file_lseek,
};
