#include <kernel/device.h>
#include <kernel/init.h>
#include <kernel/printk.h>
#include <fs/vfs.h>
#include <fs/dcache.h>
#include <lib/string.h>
#include <def/errno.h>
#include <uapi/sys/stat.h>

extern struct dentry* ramfs_mount(const struct file_system_type* self, const char* source, const void* data);

static struct dentry *devtmpfs_root = NULL;

static struct dentry* devtmpfs_mount(const struct file_system_type* self, const char* source, const void* data){
	if(!devtmpfs_root)
		return ERR_PTR(-ENODEV);

	return dentry_get(devtmpfs_root);
}

static void devtmpfs_unmount(struct super_block* sb){
	/* devtmpfs keeps a singleton root across mounts */
}

static struct file_system_type devtmpfs = {
	.name = "devtmpfs",
	.mount = devtmpfs_mount,
	.unmount = devtmpfs_unmount
};

static struct dentry* devtmpfs_lookup_dir(struct dentry *parent, const struct qstr *name, bool create){
	struct dentry *child = dcache_lookup(parent, name);
	if(child){
		if(!S_ISDIR(child->inode->mode)){
			dentry_put(child);
			return ERR_PTR(-ENOTDIR);
		}
		return child;
	}

	struct inode *dir = parent->inode;
	if(!dir->i_op || !dir->i_op->lookup)
		return ERR_PTR(-ENOSYS);

	struct dentry tmp = {
		.parent = parent,
		.name = *name,
	};

	struct inode *ino = dir->i_op->lookup(dir, &tmp);
	if(IS_ERR(ino))
		return ERR_CAST(ino);

	if(!ino){
		if(!create)
			return ERR_PTR(-ENOENT);

		if(!dir->i_op->mkdir)
			return ERR_PTR(-ENOSYS);

		int err = dir->i_op->mkdir(dir, &tmp, S_IFDIR | 0755);
		if(err < 0)
			return ERR_PTR(err);

		ino = dir->i_op->lookup(dir, &tmp);
		if(IS_ERR_OR_NULL(ino))
			return ino ? ERR_CAST(ino) : ERR_PTR(-ENOENT);
	}

	if(!S_ISDIR(ino->mode)){
		inode_put(ino);
		return ERR_PTR(-ENOTDIR);
	}

	child = dcache_add(parent, name, ino);
	inode_put(ino);
	if(!child)
		return ERR_PTR(-ENOMEM);

	return child;
}

int devtmpfs_create_node(struct device *dev){
	if(!devtmpfs_root || !dev || !dev->name || dev->devt == 0)
		return 0;

	struct dentry *cur = dentry_get(devtmpfs_root);
	const char *p = dev->name;

	while(*p == '/')
		p++;

	while(*p){
		const char *slash = strchr(p, '/');
		if(!slash){
			struct qstr name = {
				.name = p,
				.len = strlen(p),
			};

			struct inode *dir = cur->inode;
			if(!dir->i_op || !dir->i_op->mknod){
				dentry_put(cur);
				return -ENOSYS;
			}

			struct dentry node = {
				.parent = cur,
				.name = name,
			};

			umode_t mode = dev->mode;
			if((mode & S_IFMT) == 0)
				mode |= S_IFCHR | 0666;

			int err = dir->i_op->mknod(dir, &node, mode, dev->devt);
			dentry_put(cur);
			return (err == -EEXIST) ? 0 : err;
		}

		struct qstr comp = {
			.name = p,
			.len = (size_t)(slash - p),
		};

		if(comp.len > 0){
			struct dentry *next = devtmpfs_lookup_dir(cur, &comp, true);
			dentry_put(cur);
			if(IS_ERR(next))
				return PTR_ERR(next);
			cur = next;
		}

		p = slash + 1;
		while(*p == '/')
			p++;
	}

	dentry_put(cur);
	return -EINVAL;
}

int devtmpfs_delete_node(struct device *dev){
	if(!devtmpfs_root || !dev || !dev->name || dev->devt == 0)
		return 0;

	struct dentry *cur = dentry_get(devtmpfs_root);
	const char *p = dev->name;

	while(*p == '/')
		p++;

	while(*p){
		const char *slash = strchr(p, '/');
		if(!slash){
			struct qstr name = {
				.name = p,
				.len = strlen(p),
			};

			struct inode *dir = cur->inode;
			if(!dir->i_op || !dir->i_op->unlink){
				dentry_put(cur);
				return -ENOSYS;
			}

			struct dentry node = {
				.parent = cur,
				.name = name,
			};

			int err = dir->i_op->unlink(dir, &node);
			dentry_put(cur);
			return err;
		}

		struct qstr comp = {
			.name = p,
			.len = (size_t)(slash - p),
		};

		if(comp.len > 0){
			struct dentry *next = devtmpfs_lookup_dir(cur, &comp, false);
			dentry_put(cur);
			if(IS_ERR(next))
				return PTR_ERR(next);
			cur = next;
		}

		p = slash + 1;
		while(*p == '/')
			p++;
	}

	dentry_put(cur);
	return -EINVAL;
}

static int devtmpfs_populate_cb(struct device *dev){
	if(dev->devt != 0)
		devtmpfs_create_node(dev);
	return 0;
}

static int __init devtmpfs_init(void){
	devtmpfs_root = ramfs_mount(&devtmpfs, NULL, NULL);
	if(IS_ERR(devtmpfs_root)){
		int err = PTR_ERR(devtmpfs_root);
		devtmpfs_root = NULL;
		pr_err("devtmpfs: failed to initialize root (%d)\n", err);
		return err;
	}

	vfs_register_filesystem(&devtmpfs);
	device_for_each(devtmpfs_populate_cb);

	pr_info("devtmpfs: initialized\n");
	return SUCCESS;
}

fs_initcall(devtmpfs_init);
