#include <kernel/syscall.h>
#include <kernel/uaccess.h>
#include <kernel/panic.h>
#include <kernel/clock.h>
#include <def/config.h>
#include <def/errno.h>
#include <fs/vfs.h>
#include <fs/dcache.h>
#include <lib/div64.h>

#include <uapi/sys/stat.h>
#include <uapi/utime.h>

struct inode* inode_alloc(struct super_block* sb){
	struct inode* inode = NULL;

	if (sb->s_op && sb->s_op->alloc_inode){
		inode = sb->s_op->alloc_inode(sb);
	}
	else{
		panic("inode_alloc(): No alloc operation on %s!", sb->fs_type->name);
	}

	return inode;
}

struct inode* inode_new(struct super_block *sb){
	struct inode* inode = inode_alloc(sb);
	if (inode){
		inode->i_sb = sb;
		inode->nlink = 1;

		INIT_LIST_HEAD(&inode->i_sb_list);

		spinlock_init(&inode->lock);
		atomic_set(&inode->refcount, 1);
		atomic_set(&inode->version, 1);

		inode->i_mapping = &inode->i_data;
		address_space_init(&inode->i_data, inode, NULL);

		spin_lock(&sb->s_inode_lock);
		list_add(&inode->i_sb_list, &sb->s_inodes);
		spin_unlock(&sb->s_inode_lock);

		time_ns_t now_secs = clock_get_realtime_ns();
		do_div(now_secs, 1000000000);

		inode->mtime = (time_t)now_secs;
		inode->atime = (time_t)now_secs;
		inode->ctime = (time_t)now_secs;
	}

	return inode;
}

void inode_destroy(struct inode* inode){
	const struct super_operations* ops = inode->i_sb->s_op;
	if(ops && ops->destroy_inode){
		spin_lock(&inode->i_sb->s_inode_lock);
		list_remove(&inode->i_sb_list);
		spin_unlock(&inode->i_sb->s_inode_lock);

		if (inode->i_mapping)
			pagecache_destroy(inode->i_mapping);

		ops->destroy_inode(inode);
	}else{
		panic("inode_destroy(): No destroy operation on %s!", inode->i_sb->fs_type->name);
	}
}

void inode_init_special(struct inode* inode, umode_t mode, dev_t dev){
	inode->mode = mode;
	switch (inode->mode & S_IFMT) {
		case S_IFCHR:
			inode->i_fop = &def_chr_fops;
			inode->dev = dev;
			break;
		case S_IFBLK:
			inode->i_fop = &def_blk_fops;
			inode->dev = dev;
			break;
		case S_IFIFO:
			break;
		case S_IFSOCK:
			break;
		default:
			break;
	}
}

SYSCALL_DEFINE2(utime, __user const char*, filename, __user const struct utimbuf*, times){
	struct utimbuf ktimebuf;

	if(times && copy_from_user(&ktimebuf, times, sizeof(struct utimbuf))){
		return -EFAULT;
	}
	
	char kpath[PATH_MAX];

	int ret = path_copy_from_user(kpath, filename, PATH_MAX);
	if(ret < 0) return ret;

	struct dentry *dentry = vfs_walk(kpath);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	struct inode *inode = dentry->inode;

	// TODO check permitions

	time_ns_t now_secs = clock_get_realtime_ns();
	do_div(now_secs, 1000000000);

	inode->ctime = (time_t)now_secs;

	if (!times){
		inode->mtime = (time_t)now_secs;
		inode->atime = (time_t)now_secs;
	}else{
		inode->atime = (time_t)ktimebuf.actime;
		inode->mtime = (time_t)ktimebuf.modtime;
	}
	
	dentry_put(dentry);
	return 0;
}