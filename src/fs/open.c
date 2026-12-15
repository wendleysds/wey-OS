#include <kernel/syscall.h>
#include <kernel/sched.h>
#include <kernel/uaccess.h>
#include <fs/fdtable.h>
#include <fs/vfs.h>
#include <fs/dcache.h>
#include <def/errno.h>

#include <uapi/sys/stat.h>

extern struct mount *root_mount;

struct file* vfs_open(const char *restrict path, int flags, umode_t mode) {
	if (!path)
		return ERR_PTR(-EINVAL);

	if (!*path)
		return ERR_PTR(-ENOENT);

	if ((flags & O_CREAT) && (flags & O_DIRECTORY))
		return ERR_PTR(-EINVAL);

	struct dentry *parent_dentry = NULL;

	struct inode *ino = NULL;
	struct inode *parent_ino = NULL;

	struct qstr last; int trailing_slash = 0, res;
	char lastbuf[PATH_MAX];

	mode = (mode & ~S_IFMT) | S_IFREG;
	if (flags & O_CREAT) {
		parent_dentry = vfs_walk_parent(path, &last, lastbuf, &trailing_slash);
		if (IS_ERR(parent_dentry)) {

			// Edge case: opening "/" as a directory
			if (PTR_ERR(parent_dentry) == -ENOENT && path[0] == '/' && path[1] == '\0') {
				ino = root_mount->mnt_root->inode;
				inode_get(ino);
				if (flags & O_EXCL) { 
					inode_put(ino); 
					return ERR_PTR(-EEXIST); 
				}
			} else {
				return ERR_CAST(parent_dentry);
			}
		} else {
			if (trailing_slash) {
				dentry_put(parent_dentry);
				return ERR_PTR(-ENOENT);
			}

			struct inode *parent = parent_dentry->inode;
			inode_get(parent);

			struct dentry dentry = {
				.parent = parent_dentry,
				.name = last,
			};

			ino = parent->i_op->lookup(parent, &dentry);
			if (IS_ERR(ino)) {
				inode_put(parent);
				dentry_put(parent_dentry);
				return ERR_CAST(ino);
			}

			parent_ino = inode_get(parent);

			if (ino == NULL) {
				if (!parent->i_op->create) {
					inode_put(parent_ino);
					inode_put(parent);
					dentry_put(parent_dentry);
					return ERR_PTR(-ENOSYS);
				}
				
				res = parent->i_op->create(parent, &dentry, mode);
				inode_put(parent);
				dentry_put(parent_dentry);
				
				if (res < 0) {
					inode_put(parent_ino);
					return ERR_PTR(res);
				}

				struct dentry *ino_dentry = vfs_walk(path); 
				if (IS_ERR(ino_dentry)) {
					inode_put(parent_ino);
					return ERR_CAST(ino_dentry);
				}

				ino = ino_dentry->inode;
				inode_get(ino);
				dentry_put(ino_dentry);
			} else {
				inode_put(parent);
				dentry_put(parent_dentry);
				if (flags & O_EXCL) {
					inode_put(parent_ino);
					inode_put(ino);
					return ERR_PTR(-EEXIST);
				}
				if (S_ISLNK(ino->mode)) {
					inode_put(parent_ino);
					parent_ino = NULL;
					inode_put(ino);

					if (flags & O_NOFOLLOW)
						return ERR_PTR(-ELOOP);

					struct dentry *target_dentry = vfs_walk(path);
					if (IS_ERR(target_dentry))
						return ERR_CAST(target_dentry);

					ino = target_dentry->inode;
					parent_ino = target_dentry->parent
						? inode_get(target_dentry->parent->inode)
						: NULL;
					inode_get(ino);
					dentry_put(target_dentry);
				}
			}
		}
	} else {
		struct dentry *ino_dentry = (flags & O_NOFOLLOW)
			? vfs_walk_no_follow(path)
			: vfs_walk(path);

		if (IS_ERR(ino_dentry)) return ERR_CAST(ino_dentry);

		ino = ino_dentry->inode;
		parent_ino = ino_dentry->parent 
			? inode_get(ino_dentry->parent->inode) 
			: NULL;

		inode_get(ino);
		dentry_put(ino_dentry);
	}

	ino_t ino_parent_ino = parent_ino ? parent_ino->ino : ino->ino;
	if(parent_ino) inode_put(parent_ino);

	if (S_ISLNK(ino->mode)) {
		inode_put(ino);
		return ERR_PTR(-ELOOP);
	}

	if ((flags & O_DIRECTORY) && !S_ISDIR(ino->mode)) {
		inode_put(ino);
		return ERR_PTR(-ENOTDIR);
	}

	if (S_ISDIR(ino->mode) && (flags & (O_WRONLY | O_RDWR))) {
		inode_put(ino);
		return ERR_PTR(-EISDIR);
	}

	if (flags & O_TRUNC) {
		if (!(flags & (O_WRONLY | O_RDWR))) {
			inode_put(ino);
			return ERR_PTR(-EINVAL);
		}

		if (S_ISDIR(ino->mode)) {
			inode_put(ino);
			return ERR_PTR(-EISDIR);
		}

		if (!ino->i_op || !ino->i_op->setattr) {
			inode_put(ino);
			return ERR_PTR(-ENOSYS);
		}

		struct iattr attr = {
			.valid = ATTR_SIZE,
			.size = 0,
		};

		res = ino->i_op->setattr(ino, &attr);
		if (res < 0) {
			inode_put(ino);
			return ERR_PTR(res);
		}
	}

	struct file* f = (struct file*)kzalloc(sizeof(struct file));
	if (!f) {
		inode_put(ino);
		return ERR_PTR(-ENOMEM);
	}

	f->inode = ino;
	f->parent_ino = ino_parent_ino;
	f->pos = 0;
	f->flags = flags;
	f->private_data = NULL;
	f->f_op = ino->i_fop;
	atomic_set(&f->refcount, 1);

	if (f->f_op && f->f_op->open) {
		int ret = f->f_op->open(ino, f);
		if (ret) {
			file_put(f);
			return ERR_PTR(ret);
		}
	}

	if(flags & O_APPEND){
		f->pos = f->inode->size;
	}

	return f;
}

int vfs_close(struct file *file){
	if(!file){
		return -EINVAL;
	}

	int res = SUCCESS;

	if(file->f_op && file->f_op->close){
		res = file->f_op->close(file);
	}

	if(!IS_ERR_VALUE(res)){
		file_put(file);
	}

	return res;
}

static int truncate_inode(struct inode *ino, off_t length){
	if(length < 0){
		return -EINVAL;
	}

	if(S_ISDIR(ino->mode)){
		return -EISDIR;
	}

	if(!ino->i_op || !ino->i_op->setattr){
		return -ENOSYS;
	}

	struct iattr attr = {
		.valid = ATTR_SIZE,
		.size = length,
	};

	int ret = ino->i_op->setattr(ino, &attr);
	if(ret < 0){
		return ret;
	}

	return SUCCESS;
}

int vfs_ftruncate(struct file *file, off_t length){
	return truncate_inode(file->inode, length);
}

SYSCALL_DEFINE3(open, __user const char *restrict, path, int, flags, umode_t, mode){
	char kpath[PATH_MAX];

	int ret = path_copy_from_user(kpath, path, PATH_MAX);
	if(ret < 0) return ret;

	struct file* f = vfs_open(kpath, flags, mode);
	if(IS_ERR(f)){
		return PTR_ERR(f);
	}

	f->pos = 0;

	int fd = task_add_file(current, f);
	file_put(f); // file_table now holds a reference, so we can release ours

	if(IS_ERR_VALUE(fd)){
		return fd;
	}

	return fd;
}

SYSCALL_DEFINE1(close, int, fd){
	return task_remove_file(current, fd);
}

SYSCALL_DEFINE2(ftruncate, int, fd, off_t, length){
	struct file* f = file_table_get_file(current->files, fd);
	if(!f){
		return -EBADF;
	}

	if(!(f->flags & (O_WRONLY | O_RDWR))){
		file_put(f);
		return -EINVAL;
	}

	int ret = vfs_ftruncate(f, length);

	file_put(f);
	return ret;
}

SYSCALL_DEFINE2(truncate, __user const char *restrict, path, off_t, length){
	char kpath[PATH_MAX];

	int ret = path_copy_from_user(kpath, path, PATH_MAX);
	if(ret < 0) return ret;

	struct dentry *dentry = vfs_walk(kpath);
	if(IS_ERR(dentry)){
		return PTR_ERR(dentry);
	}

	ret = truncate_inode(dentry->inode, length);

	dentry_put(dentry);
	return ret;
}
