#include "uapi/sys/stat.h"
#include <device/chrdev.h>
#include <kernel/device.h>
#include <def/errno.h>
#include <mm/kheap.h>
#include <kernel/uaccess.h>
#include <kernel/init.h>
#include <fs/vfs.h>
#include <lib/string.h>

static ssize_t mem_no_op_read(struct file *f, void *buf, size_t count, off_t *off) {
    return 0;
}

static ssize_t mem_no_op_write(struct file *f, const void *buf, size_t count, off_t *off) {
    return (ssize_t)count;
}

static off_t mem_no_op_lseek(struct file *f, off_t offset, int whence) {
    return 0;
}

static ssize_t mem_zero_read(struct file *f, void *buf, size_t count, off_t *off) {
    memset(buf, 0, count);
    return (ssize_t)count;
}

static ssize_t mem_no_space(struct file *f, const void *buf, size_t count, off_t *off) {
    return -ENOSPC;
}

static const struct file_operations mem_null_fops = {
    .read = mem_no_op_read,
    .write = mem_no_op_write,
    .lseek = mem_no_op_lseek,
};

static const struct file_operations mem_zero_fops = {
    .read = mem_zero_read,
    .write = mem_no_op_write,
    .lseek = mem_no_op_lseek,
};

static const struct file_operations mem_full_fops = {
    .read = mem_zero_read,
    .write = mem_no_space,
    .lseek = mem_no_op_lseek,
};

static int mem_open (struct inode *ino, struct file *file){
    const unsigned int major = MAJOR(ino->dev);
	const unsigned int minor = MINOR(ino->dev);

    if(major != 1) return -ENODEV;

    switch(minor){
        case 0: file->f_op = &mem_null_fops; break;
        case 1: file->f_op = &mem_zero_fops; break;
        case 2: file->f_op = &mem_full_fops; break;
        default: return -ENODEV;
    }

    return 0;
};

static const struct file_operations mem_fops = {
    .open = mem_open,
};

static int __init mem_init(void){
    int ret;
    if ((ret = chardev_register(1, 0, 3, "mem", &mem_fops))) return ret;

    device_create(MKDEV(1, 0), NULL, "null", S_IFCHR | 00666);
    device_create(MKDEV(1, 1), NULL, "zero", S_IFCHR | 00666);
    device_create(MKDEV(1, 2), NULL, "full", S_IFCHR | 00666);

    return ret;
}

device_initcall(mem_init);
