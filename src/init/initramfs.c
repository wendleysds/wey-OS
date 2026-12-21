#include <kernel/init.h>
#include <kernel/panic.h>
#include <kernel/printk.h>
#include <kernel/device.h>
#include <def/errno.h>
#include <lib/cpio.h>
#include <lib/string.h>
#include <fs/vfs.h>
#include <mm/page.h>

#include <uapi/sys/stat.h>

extern char __initramfs_start[];
extern unsigned long __initramfs_size;

extern unsigned long ramdisk_ptr;
extern unsigned long ramdisk_size;

static inline bool __init is_unsafe_or_dot_path(const char *path)
{
	const char *p = path;

	if (!path || !*path)
		return true;

	if (strcmp(path, ".") == 0 || strcmp(path, "./") == 0)
		return true;

	while (*p) {
		if (p[0] == '.' && p[1] == '.' && (p[2] == '\0' || p[2] == '/'))
			return true;

		while (*p && *p != '/')
			p++;
		while (*p == '/')
			p++;
	}

	return false;
}

static inline int __init unpack_write_all(struct file *file, const uint8_t *buf, size_t len) {
	size_t offset = 0;

	while (offset < len) {
		const ssize_t written = vfs_write(file, buf + offset, len - offset);

		if (written < 0)
			return (int)written;
		if (written == 0)
			return -EIO;

		offset += written;
	}

	return 0;
}

static int __init unpack_regular_file(const struct cpio_file_iter *cpio) {
	struct file *file;
	int err;

	file = vfs_open(cpio->name, O_CREAT | O_TRUNC | O_WRONLY, cpio->mode);
	if (IS_ERR(file)) {
		pr_err("Initrd: open %s failed: %ld\n", cpio->name, PTR_ERR(file));
		return PTR_ERR(file);
	}

	err = unpack_write_all(file, cpio->content_ptr, cpio->filesize);
	vfs_close(file);

	if (err) {
		pr_err("Initrd: write %s failed: %d\n", cpio->name, err);
		vfs_unlink(cpio->name);
		return err;
	}

	return 0;
}

static int __init unpack_entry(const struct cpio_file_iter *cpio) {
	int err;

	if (S_ISDIR(cpio->mode)) {
		err = vfs_mkdir(cpio->name, cpio->mode);
		if(err == -EEXIST) {
			err = OK;
		} else if (err) {
			pr_err("Initrd: mkdir %s failed: %d\n", cpio->name, err);
		}

		return err;
	}

	if (S_ISREG(cpio->mode))
		return unpack_regular_file(cpio);

	err = vfs_mknod(cpio->name, cpio->mode, MKDEV(cpio->rdevmajor, cpio->rdevminor));
	if (err)
		pr_err("Initrd: mknod %s failed: %d\n", cpio->name, err);

	return err;
}

static int __init unpack(const uint8_t *initrd_ptr, size_t initrd_size) {
	const uint8_t *cursor = NULL;
	struct cpio_file_iter cpio;
	int ret;

	while ((ret = cpio_initramfs_iterate(initrd_ptr, initrd_size, &cursor, &cpio)) > 0) {
		if (is_unsafe_or_dot_path(cpio.name))
			continue;

		ret = unpack_entry(&cpio);
		if (ret)
			return ret;

		pr_debug("Initrd: unpacked: name=%s mode=%#o filesize=%u\n",
			cpio.name, cpio.mode, cpio.filesize
		);
	}

	return ret;
}

static int __init unpack_initrd(void){
	int res = OK;

	if(__initramfs_size || ramdisk_size){
		pr_info("Initrd: Unpacking initrd ...\n");
	}

	if((size_t)__initramfs_size != 0){
		res = unpack(
			(void*)__initramfs_start,
			(size_t)__initramfs_size
		);

		if(res) panic("Initrd: internal ramfs unpack failed! %d", res);
	}

	if(ramdisk_size > 0){
		res = unpack(
			(void*)ramdisk_ptr,
			(size_t)ramdisk_size
		);

		buddy_add_memory(
			ramdisk_ptr,
			ramdisk_size
		);
	}

	return res;
}

late_initcall(unpack_initrd);
