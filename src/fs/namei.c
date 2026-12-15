#include <kernel/syscall.h>
#include <kernel/uaccess.h>
#include <lib/string.h>
#include <def/config.h>
#include <def/errno.h>
#include <fs/vfs.h>
#include <fs/dcache.h>

#include <uapi/sys/stat.h>

#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4

static DEFINE_SPINLOCK(rename_lock);

static inline bool is_dot(const struct qstr *n) {
	return
		(n->len == 1 && n->name[0] == '.') ||
		(n->len == 2 && n->name[0] == '.' && n->name[1] == '.');
}

int vfs_mknod(const char *restrict path, umode_t mode, dev_t dev){
	struct qstr name; int trailing_slash = 0, res;
	char lastbuf[PATH_MAX];

	struct dentry *parent_dentry = vfs_walk_parent(path, &name, lastbuf, &trailing_slash);
	if(IS_ERR(parent_dentry)){
		return PTR_ERR(parent_dentry);
	}

	struct inode* parent = parent_dentry->inode;
	inode_get(parent);

	if(!parent->i_op || !parent->i_op->mknod){
		res = -ENOSYS;
		goto put_parent;
	}

	struct dentry dentry = {
		.parent = parent_dentry,
		.name = name,
	};

	res = parent->i_op->mknod(parent, &dentry, mode, dev);

put_parent:
	inode_put(parent);
	dentry_put(parent_dentry);
	return res;
}

int vfs_link(const char *restrict oldpath, const char *restrict newpath){
	struct dentry *old_d = vfs_walk_no_follow(oldpath);
	if (IS_ERR(old_d)) return PTR_ERR(old_d);

	int res;
	if (S_ISDIR(old_d->inode->mode)) {
		res = -EPERM;
		goto out_old;
	}

	struct qstr name; int slash = 0;
	char lastbuf[PATH_MAX];

	struct dentry *new_parent = vfs_walk_parent(newpath, &name, lastbuf, &slash);
	if (IS_ERR(new_parent)) {
		res = PTR_ERR(new_parent);
		goto out_old;
	}

	struct inode *dir = new_parent->inode;
	if (slash || is_dot(&name)) {
		res = -ENOENT;
	} else if (dir->i_sb != old_d->inode->i_sb) {
		res = -EXDEV;
	} else if (!dir->i_op || !dir->i_op->link) {
		res = -EPERM;
	} else {
		struct dentry new_stack = {
			.parent = new_parent,
			.name = name
		};

		res = dir->i_op->link(old_d, dir, &new_stack);
	}

	dentry_put(new_parent);
out_old:
	dentry_put(old_d);
	return res;
}

int vfs_unlink(const char *restrict path){
	struct qstr name; int trailing_slash = 0, res;
	char lastbuf[PATH_MAX];

	struct dentry *parent_dentry = vfs_walk_parent(path, &name, lastbuf, &trailing_slash);
	if (IS_ERR(parent_dentry)) return PTR_ERR(parent_dentry);

	struct inode *parent = parent_dentry->inode;
	inode_get(parent);

	if (trailing_slash) {
		res = -ENOTDIR;
		goto put_parent;
	}

	if (is_dot(&name)) {
		res = -EISDIR;
		goto put_parent;
	}

	if (!parent->i_op || !parent->i_op->unlink) {
		res = -ENOSYS;
		goto put_parent;
	}

	struct path target;
	res = vfs_lookup_path(parent_dentry, &name, &target);
	if (res) goto put_parent;

	if (target.mount) {
		res = -EBUSY;
	} else if (S_ISDIR(target.dentry->inode->mode)) {
		res = -EISDIR;
	} else {
		res = parent->i_op->unlink(parent, target.dentry);
		if (!res) d_drop(target.dentry);
	}

	dentry_put(target.dentry);

put_parent:
	inode_put(parent);
	dentry_put(parent_dentry);
	return res;
}

int vfs_mkdir(const char *restrict path, umode_t mode){
	struct qstr name; int res;
	char lastbuf[PATH_MAX];

	struct dentry *parent_dentry = vfs_walk_parent(path, &name, lastbuf, NULL);
	if(IS_ERR(parent_dentry)){
		return PTR_ERR(parent_dentry);
	}

	struct inode* parent = parent_dentry->inode;
	inode_get(parent);

	if ((name.len == 1 && name.name[0] == '.') || 
		(name.len == 2 && name.name[0] == '.' && name.name[1] == '.')) {
		res = -EEXIST;
		goto put_parent;
	}

	if (!parent->i_op || !parent->i_op->mkdir || !parent->i_op->lookup) {
		res = -ENOSYS;
		goto put_parent;
	}

	struct dentry dentry = {
		.parent = parent_dentry,
		.name = name,
	};

	struct inode *child = parent->i_op->lookup(parent, &dentry);
	if (child) {
		if (IS_ERR(child)) {
			res = PTR_ERR(child);
			goto put_parent;
		}
		inode_put(child);

		res = -EEXIST;
		goto put_parent;
	}
	
	res = parent->i_op->mkdir(parent, &dentry, mode);

put_parent:
	inode_put(parent);
	dentry_put(parent_dentry);
	return res;
}

int vfs_rmdir(const char *restrict path){
	struct qstr name; int trailing_slash = 0, res;
	char lastbuf[PATH_MAX];

	struct dentry *parent_dentry = vfs_walk_parent(path, &name, lastbuf, &trailing_slash);
	if (IS_ERR(parent_dentry))
		return PTR_ERR(parent_dentry);

	struct inode *parent = parent_dentry->inode;
	inode_get(parent);

	if (name.len == 1 && name.name[0] == '.') {
		res = -EINVAL;
		goto put_parent;
	}

	if (name.len == 2 && name.name[0] == '.' && name.name[1] == '.') {
		res = -ENOTEMPTY;
		goto put_parent;
	}

	if (!parent->i_op || !parent->i_op->rmdir || !parent->i_op->lookup) {
		res = -ENOSYS;
		goto put_parent;
	}

	struct path target;
	res = vfs_lookup_path(parent_dentry, &name, &target);
	if (res)
		goto put_parent;

	if (target.mount) {
		res = -EBUSY;
	} else if (!S_ISDIR(target.dentry->inode->mode)) {
		res = -ENOTDIR;
	} else {
		res = parent->i_op->rmdir(parent, target.dentry);
		if (!res)
			d_drop(target.dentry);
	}

	dentry_put(target.dentry);

put_parent:
	inode_put(parent);
	dentry_put(parent_dentry);
	return res;
}

int vfs_rename(const char *oldpath, const char *newpath) {
	struct qstr old_name, new_name;
	struct path src = {0}, dst = {0};

	int old_slash = 0, new_slash = 0, res = 0;
	struct dentry *old_d = NULL, *new_d = NULL;

	char oldbuf[PATH_MAX], newbuf[PATH_MAX];

	spin_lock(&rename_lock);

	struct dentry *old_parent = vfs_walk_parent(oldpath, &old_name, oldbuf, &old_slash);
	if (IS_ERR(old_parent)) {
		res = PTR_ERR(old_parent);
		goto out_unlock; 
	}

	struct dentry *new_parent = vfs_walk_parent(newpath, &new_name, newbuf, &new_slash);
	if (IS_ERR(new_parent)) {
		res = PTR_ERR(new_parent);
		goto out_old_parent;
	}

	struct inode *old_dir = old_parent->inode;
	struct inode *new_dir = new_parent->inode;

	if (is_dot(&old_name) || is_dot(&new_name)) {
		res = -EINVAL;
	} else if (old_dir->i_sb != new_dir->i_sb) {
		res = -EXDEV;
	} else if (!old_dir->i_op || !old_dir->i_op->rename) {
		res = -ENOSYS;
	}

	if (res < 0) goto out_parents;

	res = vfs_lookup_path(old_parent, &old_name, &src);
	if (res) goto out_parents;

	old_d = src.dentry;
	if (src.mount) {
		res = -EBUSY;
		goto out;
	}

	const bool is_dir = S_ISDIR(old_d->inode->mode);
	if ((old_slash || new_slash) && !is_dir) { 
		res = -ENOTDIR;
		goto out;
	}

	res = vfs_lookup_path(new_parent, &new_name, &dst);
	if (res == 0) {
		new_d = dst.dentry;
		if (dst.mount) {
			res = -EBUSY;
			goto out;
		}
	} else if (res != -ENOENT) {
		goto out;
	}

	if (new_d == old_d) { 
		res = 0;
		goto out; 
	}

	if (new_d) {
		const bool new_is_dir = S_ISDIR(new_d->inode->mode);
		if (is_dir && !new_is_dir) {
			res = -ENOTDIR;
			goto out;
		}
		if (!is_dir && new_is_dir) {
			res = -EISDIR;
			goto out;
		}
	}

	if (is_dir) {
		for (struct dentry *p = new_parent; ; p = p->parent) {
			if (p == old_d) {
				res = -EINVAL;
				goto out;
			}
			if (p->parent == p) break;
		}
	}

	struct dentry new_stack = {
		.parent = new_parent,
		.name = new_name
	};

	res = old_dir->i_op->rename(old_dir, old_d, new_dir, &new_stack);

	if (res == 0) {
		if (new_d) d_drop(new_d);
		d_move(old_d, new_parent, &new_name);
	}

out:
	if (new_d) dentry_put(new_d);
	if (old_d) dentry_put(old_d);
out_parents:
	dentry_put(new_parent);
out_old_parent:
	dentry_put(old_parent);
out_unlock:
	spin_unlock(&rename_lock);
	return res;
}

int vfs_symlink(const char *target, const char *linkpath) {
	char lastbuf[PATH_MAX];
	struct qstr name; int slash = 0, res;

	struct dentry *pd = vfs_walk_parent(linkpath, &name, lastbuf, &slash);
	if (IS_ERR(pd)) return PTR_ERR(pd);

	struct inode *dir = pd->inode;
	inode_get(dir);

	if (slash || is_dot(&name))                         { res = -ENOENT; goto out; }
	if (!dir->i_op || !dir->i_op->symlink || !dir->i_op->lookup) { res = -EPERM; goto out; }

	struct dentry d = { .parent = pd, .name = name };
	struct inode *ex = dir->i_op->lookup(dir, &d);
	if (ex) {
		if (!IS_ERR(ex)) inode_put(ex);
		res = IS_ERR(ex) ? PTR_ERR(ex) : -EEXIST;
		goto out;
	}
	res = dir->i_op->symlink(dir, &d, target);
out:
	inode_put(dir);
	dentry_put(pd);
	return res;
}

ssize_t vfs_readlink(const char *path, char *buf, size_t size) {
	struct dentry *d = vfs_walk_no_follow(path);
	if (IS_ERR(d)) return PTR_ERR(d);

	struct inode *ino = d->inode;
	ssize_t res = S_ISLNK(ino->mode) && ino->i_op && ino->i_op->readlink
		? ino->i_op->readlink(ino, buf, size)
		: -EINVAL;
	dentry_put(d);
	return res;
}

SYSCALL_DEFINE1(unlink, __user const char*, path){
	char kpath[PATH_MAX];

	int ret = path_copy_from_user(kpath, path, PATH_MAX);
	if (ret < 0) return ret;

	return vfs_unlink(kpath);
}

SYSCALL_DEFINE2(link, __user const char*, oldpath, __user const char*, newpath){
	char kold[PATH_MAX], knew[PATH_MAX];

	int ret = path_copy_from_user(kold, oldpath, PATH_MAX);
	if (ret < 0) return ret;

	ret = path_copy_from_user(knew, newpath, PATH_MAX);
	if (ret < 0) return ret;

	return vfs_link(kold, knew);
}

SYSCALL_DEFINE2(symlink, __user const char *, target, __user const char *, linkpath){
	char kt[PATH_MAX], kl[PATH_MAX];

	int r = path_copy_from_user(kt, target, PATH_MAX);
	if (r < 0) return r;

	r = path_copy_from_user(kl, linkpath, PATH_MAX);
	if (r < 0) return r;

	return vfs_symlink(kt, kl);
}

SYSCALL_DEFINE3(readlink, __user const char *, path, __user char *, buf, size_t, size){
	char kp[PATH_MAX], kb[PATH_MAX];

	int r = path_copy_from_user(kp, path, PATH_MAX); 
	if (r < 0) return r;

	if (size > sizeof(kb)) size = sizeof(kb);

	ssize_t n = vfs_readlink(kp, kb, size);
	if (n < 0) return n;

	return copy_to_user(buf, kb, n) ? -EFAULT : n;
}


SYSCALL_DEFINE2(mkdir, __user const char*, path, umode_t, mode){
	char kpath[PATH_MAX];

	int ret = path_copy_from_user(kpath, path, PATH_MAX);
	if(ret < 0) return ret;

	return vfs_mkdir(kpath, mode);
}

SYSCALL_DEFINE1(rmdir, __user const char*, path){
	char kpath[PATH_MAX];

	int ret = path_copy_from_user(kpath, path, PATH_MAX);
	if(ret < 0) return ret;

	return vfs_rmdir(kpath);
}

SYSCALL_DEFINE2(rename, __user const char*, oldpath, __user const char*, newpath) {
    char koldpath[PATH_MAX];
    char knewpath[PATH_MAX];

    int ret = path_copy_from_user(koldpath, oldpath, PATH_MAX);
    if (ret < 0) return ret;

    ret = path_copy_from_user(knewpath, newpath, PATH_MAX);
    if (ret < 0) return ret;

    return vfs_rename(koldpath, knewpath);
}

SYSCALL_DEFINE2(access, __user const char*, path, int, mode){
	char kpath[PATH_MAX];

	if (mode & ~(R_OK | W_OK | X_OK))
		return -EINVAL;

	int len = path_copy_from_user(kpath, path, PATH_MAX);
	if (len < 0) return len;

	struct dentry *d = vfs_walk(kpath);
	if (IS_ERR(d)) return PTR_ERR(d);

	struct inode *ino = d->inode;
	int res = 0;

	if (
		(mode & X_OK) && 
		!S_ISDIR(ino->mode) &&
	    !(ino->mode & (S_IXUSR | S_IXGRP | S_IXOTH))
	) res = -EACCES;

	dentry_put(d);
	return res;
}