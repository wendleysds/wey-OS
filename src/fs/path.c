#include <kernel/uaccess.h>
#include <kernel/syscall.h>
#include <kernel/sched.h>
#include <fs/vfs.h>
#include <fs/dcache.h>
#include <def/config.h>
#include <def/errno.h>
#include <lib/string.h>

#include <uapi/sys/stat.h>

#define WALK_PARENT   BIT(0)
#define LOOKUP_FOLLOW BIT(1)

#define MAX_SYMLINKS 8

extern struct mount *root_mount;

int path_iterate(const char** cursor, struct qstr *comp, int *has_trailing_slash) {
	const char* path = *cursor;

	while (*path == '/')
		path++;

	if (*path == '\0') {
		return 0;
	}

	comp->name = path;

	while (*path != '/' && *path != '\0')
		path++;

	comp->len = path - comp->name;

	const char *lookahead = path;
	while (*lookahead == '/')
		lookahead++;

	if (*lookahead == '\0' && *path == '/') {
		if (has_trailing_slash) {
			*has_trailing_slash = 1;
		}
	} else {
		if (has_trailing_slash) {
			*has_trailing_slash = 0;
		}
	}

	*cursor = path;
	return 1;
}

static int symlink_splice(struct inode *ino, char *buf, const char *rest, int *links){
	if (++*links > MAX_SYMLINKS)
		return -ELOOP;

	if (!ino->i_op || !ino->i_op->readlink)
		return -EINVAL;

	char target[PATH_MAX];
	ssize_t tl = ino->i_op->readlink(ino, target, sizeof(target) - 1);

	if (tl < 0)
		return tl;

	if (tl == 0)
		return -ENOENT;

	target[tl] = '\0';

	size_t rl = strlen(rest);
	size_t sep = (rl && rest[0] != '/' && target[tl - 1] != '/') ? 1 : 0;
	if ((size_t)tl + sep + rl >= PATH_MAX)
		return -ENAMETOOLONG;

	if (rl)
		memmove(buf + tl + sep, rest, rl + 1);
	else
		buf[tl] = '\0';

	memcpy(buf, target, tl);
	if (sep)
		buf[tl] = '/';

	return 0;
}

int vfs_lookup_path(struct dentry *parent, struct qstr *name, struct path *res){
	if (!parent->inode->i_op || !parent->inode->i_op->lookup)
		return -ENOSYS;

	struct dentry *child = dcache_lookup(parent, name);
	if (!child) {
		struct dentry dentry = {
			.parent = parent,
			.name = *name,
		};
		struct inode *ino = parent->inode->i_op->lookup(parent->inode, &dentry);
		if (IS_ERR_OR_NULL(ino))
			return ino ? PTR_ERR(ino) : -ENOENT;

		child = dcache_add(parent, name, ino);
		inode_put(ino);
		if (!child){
			return -ENOMEM;
		}
	}

	res->dentry = child;
	res->mount = NULL;

	spin_lock(&child->lock);
	if (child->mounted_here){
		res->mount = child->mounted_here;
	}
	spin_unlock(&child->lock);

	return SUCCESS;
}

static int path_walk(const char *path, unsigned int flags, struct path *res, struct qstr *last, char *lastbuf, int *trailing_slash){
	if (!root_mount) return -EINVAL;
	if (!path || ((flags & WALK_PARENT) && !*path)) return -ENOENT;

	struct mount *mnt;
	struct dentry *cur;

	if (path[0] == '/' || !current || !current->cwd.dentry) {
		mnt = root_mount;
		cur = root_mount->mnt_root;
	} else {
		mnt = current->cwd.mount;
		cur = current->cwd.dentry;
	}
	dentry_get(cur);

	char buf[PATH_MAX];
	const char *cursor = path;
	struct qstr comp;
	int has_slash = 0;
	int links = 0;

	while (path_iterate(&cursor, &comp, &has_slash)) {
		if (flags & WALK_PARENT) {
			const char *tmp = cursor;
			struct qstr nxt;
			int nxt_slash = 0;

			if (!path_iterate(&tmp, &nxt, &nxt_slash)) {
				if (comp.len >= PATH_MAX) {
					dentry_put(cur);
					return -ENAMETOOLONG;
				}

				memcpy(lastbuf, comp.name, comp.len);
				lastbuf[comp.len] = '\0';
				last->name = lastbuf;
				last->len  = comp.len;

				if (trailing_slash) *trailing_slash = has_slash;
				res->mount = mnt;
				res->dentry = cur;
				return SUCCESS;
			}
		}

		if (comp.len == 1 && comp.name[0] == '.')
			continue;

		if (comp.len == 2 && comp.name[0] == '.' && comp.name[1] == '.') {
			if (cur == root_mount->mnt_root)
				continue;

			if (cur == mnt->mnt_root) {
				struct dentry *up = dentry_get(mnt->mnt_mountpoint->parent);
				dentry_put(cur);
				cur = up;
				mnt = mnt->parent;
				continue;
			}

			struct dentry *up = dentry_get(cur->parent);
			dentry_put(cur);
			cur = up;
			continue;
		}

		struct path next;
		int err = vfs_lookup_path(cur, &comp, &next);
		if (err != SUCCESS) {
			dentry_put(cur);
			return err;
		}

		struct inode *ino = next.dentry->inode;

		if (S_ISLNK(ino->mode) && (*cursor != '\0' || (flags & LOOKUP_FOLLOW))) {
			err = symlink_splice(ino, buf, cursor, &links);
			dentry_put(next.dentry);
			if (err) {
				dentry_put(cur);
				return err;
			}

			if (buf[0] == '/') {
				dentry_put(cur);
				mnt = root_mount;
				cur = dentry_get(root_mount->mnt_root);
			}

			cursor = buf;
			continue;
		}

		dentry_put(cur);
		cur = next.dentry;

		if (next.mount) {
			struct dentry *mroot = dentry_get(next.mount->mnt_root);
			dentry_put(cur);
			cur = mroot;
			mnt = next.mount;
		}
	}

	if (flags & WALK_PARENT) {
		dentry_put(cur);
		return -ENOENT;
	}

	if (has_slash && !S_ISDIR(cur->inode->mode)) {
		dentry_put(cur);
		return -ENOTDIR;
	}

	res->mount = mnt;
	res->dentry = cur;
	return SUCCESS;
}

int vfs_walk_path_no_follow(const char *path, struct path *res) {
	return path_walk(path, 0, res, NULL, NULL, NULL);
}

int vfs_walk_path(const char *path, struct path *res) {
	return path_walk(path, LOOKUP_FOLLOW, res, NULL, NULL, NULL);
}

struct dentry *vfs_walk_parent(const char *path, struct qstr *last, char *lastbuf, int *trailing_slash) {
	struct path p;
	int err = path_walk(path, WALK_PARENT, &p, last, lastbuf, trailing_slash);
	return err ? ERR_PTR(err) : p.dentry;
}

struct dentry* vfs_walk(const char *path){
	if(!root_mount) return ERR_PTR(-EINVAL);

	struct path p;
	int res = vfs_walk_path(path, &p);
	if(IS_ERR_VALUE(res)){
		return ERR_PTR(res);
	}

	return p.dentry;
}

struct dentry* vfs_walk_no_follow(const char *path){
	if(!root_mount) return ERR_PTR(-EINVAL);

	struct path p;
	int res = vfs_walk_path_no_follow(path, &p);
	if(IS_ERR_VALUE(res)){
		return ERR_PTR(res);
	}

	return p.dentry;
}

int vfs_chdir(const char *path) {
	struct path p;
	int err = vfs_walk_path(path, &p);
	if (err != SUCCESS) return err;

	if (!S_ISDIR(p.dentry->inode->mode)) {
		dentry_put(p.dentry);
		return -ENOTDIR;
	}

	if (current->cwd.dentry) {
		dentry_put(current->cwd.dentry);
	}

	current->cwd.dentry = p.dentry;
	current->cwd.mount  = p.mount;

	return SUCCESS;
}

int path_copy_from_user(char* kpath, __user const char* upath, size_t maxlen){
	for(size_t i = 0; i < maxlen; i++){
		if(copy_from_user(kpath + i, upath + i, 1)){
			return -EFAULT;
		}

		if(!kpath[i]){
			return i+1;
		}
	}
	return -ENAMETOOLONG;
}

SYSCALL_DEFINE1(chdir, __user const char*, path){
	if(!root_mount) return -EINVAL;

	char kpath[PATH_MAX];

	int ret = path_copy_from_user(kpath, path, PATH_MAX);
	if(ret < 0) return ret;
	
	struct path p;
	int err = vfs_walk_path(kpath, &p);
	if (err != SUCCESS) return err;

	if (!S_ISDIR(p.dentry->inode->mode)) {
		dentry_put(p.dentry);
		return -ENOTDIR;
	}

	if (current->cwd.dentry) {
		dentry_put(current->cwd.dentry);
	}

	current->cwd.dentry = p.dentry;
	current->cwd.mount  = p.mount;

	return SUCCESS;
}

SYSCALL_DEFINE2(getcwd, __user char*, buff, size_t, len) {
	if (len == 0) return -EINVAL;

	struct mount  *mnt  = current->cwd.mount;
	struct dentry *cur  = dentry_get(current->cwd.dentry);
	struct dentry *root = root_mount->mnt_root;

	size_t pos = len - 1;
	if (copy_to_user(buff + pos, "\0", 1)) {
		dentry_put(cur);
		return -EFAULT;
	}

	while (cur != root) {
		if (cur == mnt->mnt_root) {
			struct dentry *mp = dentry_get(mnt->mnt_mountpoint);
			dentry_put(cur);
			cur = mp;
			mnt = mnt->parent;
			continue;
		}

		const size_t namelen = cur->name.len;
		if (pos < namelen + 1) {
			dentry_put(cur);
			return -ERANGE;
		}

		pos -= namelen;
		if (copy_to_user(buff + pos, cur->name.name, namelen)) {
			dentry_put(cur);
			return -EFAULT;
		}

		pos--;
		if (copy_to_user(buff + pos, "/", 1)) {
			dentry_put(cur);
			return -EFAULT;
		}

		struct dentry *parent = dentry_get(cur->parent);
		dentry_put(cur);
		cur = parent;
	}
	dentry_put(cur);

	if (pos == len - 1) {
		if (len < 2) return -ERANGE;
		pos--;
		if (copy_to_user(buff + pos, "/", 1)) return -EFAULT;
	}

	const size_t path_len = len - pos;

	if (pos > 0) {
		char c;
		for (size_t i = 0; i < path_len; i++) {
			if (copy_from_user(&c, buff + pos + i, 1)) return -EFAULT;
			if (copy_to_user(buff + i, &c, 1)) return -EFAULT;
		}
	}

	return path_len;
}
