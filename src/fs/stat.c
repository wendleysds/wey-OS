#include <kernel/syscall.h>
#include <kernel/uaccess.h>
#include <lib/string.h>
#include <def/config.h>
#include <def/errno.h>
#include <fs/vfs.h>
#include <fs/dcache.h>

#include <uapi/sys/stat.h>

int vfs_simple_getattr(struct inode *ino, struct stat *statbuf){
    statbuf->st_ino = ino->ino;
	statbuf->st_size = ino->size;
	statbuf->st_blocks = ino->blocks;

	statbuf->st_uid = 0;
	statbuf->st_gid = 0;

	statbuf->st_dev = ino->dev;
	statbuf->st_nlink = ino->nlink;
	statbuf->st_mode = ino->mode;

    statbuf->st_atim.tv_sec = ino->atime;
    statbuf->st_ctim.tv_sec = ino->ctime;
    statbuf->st_mtim.tv_sec = ino->mtime;

    return 0;
}

int vfs_getattr(const char *restrict path, struct stat *restrict statbuf, int dereflink){
    if(!path || !statbuf){
        return -EINVAL;
    }

    memset(statbuf, 0, sizeof(struct stat));

    struct dentry *d = dereflink
        ? vfs_walk_no_follow(path)
        : vfs_walk(path);

    if(IS_ERR(d)){
        return PTR_ERR(d);
    }

    struct inode *ino = d->inode;
    inode_get(ino);
    dentry_put(d);

    int res;
    if(ino->i_op && ino->i_op->getattr){
        res = ino->i_op->getattr(ino, statbuf);
        goto out;
    }

    res = vfs_simple_getattr(ino, statbuf);

out:
    inode_put(ino);
    return res;
}

static int do_stat(__user const char *restrict pathname, __user struct stat *restrict statbuf, int deref){
    struct stat kstat;
    char kpath[PATH_MAX];

	int ret = path_copy_from_user(kpath, pathname, PATH_MAX);
	if(ret < 0) return ret;

    ret = vfs_getattr(kpath, &kstat, deref);
    if(ret) {
        return ret;
    }

    ret = copy_to_user(statbuf, &kstat, sizeof(*statbuf));
    return ret ? -EFAULT : 0;
}

SYSCALL_DEFINE2(stat, __user const char *restrict, pathname, __user struct stat *restrict, statbuf){
    return do_stat(pathname, statbuf, 0);
}

SYSCALL_DEFINE2(lstat, __user const char *restrict, pathname, __user struct stat *restrict, statbuf){
    return do_stat(pathname, statbuf, 1);
}
