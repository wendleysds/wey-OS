#include <kernel/syscall.h>
#include <kernel/uaccess.h>
#include <mm/kmap.h>
#include <fs/vfs.h>
#include <fs/dcache.h>
#include <def/config.h>
#include <def/errno.h>
#include <lib/string.h>

#include <uapi/sys/stat.h>

static LIST_HEAD(file_systems);
static DEFINE_SPINLOCK(file_system_lock);
static DEFINE_SPINLOCK(mount_lock);
struct mount *root_mount = NULL;

void vfs_register_filesystem(struct file_system_type *fs) {
	spin_lock(&file_system_lock);
	list_add(&fs->list, &file_systems);
	spin_unlock(&file_system_lock);
}

void vfs_unregister_filesystem(struct file_system_type *fs) {
	spin_lock(&file_system_lock);
	list_remove(&fs->list);
	spin_unlock(&file_system_lock);
}

static const struct file_system_type *find_fs_by_name(const char *name) {
	struct file_system_type *tmp, *fs = NULL;
	spin_lock(&file_system_lock);

	list_for_each_entry(tmp, &file_systems, list) {
	if (strcmp(tmp->name, name) == 0) {
			fs = tmp;
			break;
		}
	}

	spin_unlock(&file_system_lock);
	return fs;
}

static unsigned int inode_owned_refs(const struct super_block *sb, const struct inode *ino)
{
	if (ino == sb->root_inode)
		return 1;
	if (sb->flags & SB_PIN_BY_NLINK)
		return ino->nlink;
	return 0;
}

static bool sb_has_busy_inodes(struct mount *mnt)
{
	struct super_block *sb = mnt->mnt_sb;
	struct inode *ino;
	bool busy = false;

	spin_lock(&sb->s_inode_lock);
	list_for_each_entry(ino, &sb->s_inodes, i_sb_list) {
		int expected = inode_owned_refs(sb, ino);

		if (ino == sb->root_inode)
			expected++;

		if (atomic_read(&ino->refcount) > expected) {
			busy = true;
			break;
		}
	}
	spin_unlock(&sb->s_inode_lock);

	return busy;
}

struct super_block *super_alloc() {
	struct super_block *sb = (struct super_block*)kzalloc(sizeof(struct super_block));
	if (sb) {
		INIT_LIST_HEAD(&sb->s_sbs);
		INIT_LIST_HEAD(&sb->s_inodes);
		spinlock_init(&sb->s_inode_lock);
	}
	return sb;
}

void super_destroy(struct super_block *sb) { 
	kfree(sb); 
}

static int do_umount(struct mount *mount)
{
	struct super_block *sb = mount->mnt_sb;
	struct inode *ino, *tmp;

	if (!list_empty(&mount->children))
		return -EBUSY;

	if (mount->mnt_root && atomic_read(&mount->mnt_root->refcount) > 1)
		return -EBUSY;

	if (sb_has_busy_inodes(mount))
		return -EBUSY;

	if (mount->mnt_root) {
		dentry_put(mount->mnt_root);
		mount->mnt_root = NULL;
	}

	list_for_each_entry_safe(ino, tmp, &sb->s_inodes, i_sb_list) {
		ino->nlink = 0;
		inode_destroy(ino);
	}

	if (sb->fs_type->unmount)
		sb->fs_type->unmount(sb);

	if (mount->parent)
		list_remove(&mount->sibling);

	if (mount == root_mount)
		root_mount = NULL;

	kfree(mount);
	super_destroy(sb);
	return SUCCESS;
}

struct dentry *d_make_root(struct inode *root_inode) {
	if (!root_inode) return NULL;
	struct qstr root_name = { .name = "/", .len = 1 };
	return dcache_add(NULL, &root_name, root_inode);
}

int vfs_mount(const char *source, const char *mountpoint, const char *fs_name, unsigned long flags, const void *data) {
	const struct file_system_type *target_fs = find_fs_by_name(fs_name);
	struct path target_point;
	struct mount *mount = NULL;
	struct dentry *root_dentry = NULL;
	int ret;

	memset(&target_point, 0, sizeof(struct path));

	if (!target_fs) {
		return -ENOENT;
	}

	if (root_mount) {
		ret = vfs_walk_path(mountpoint, &target_point);
		if (IS_ERR_VALUE(ret)) {
			return ret;
		}

		if (!S_ISDIR(target_point.dentry->inode->mode)) {
			ret = -ENOTDIR;
			goto out_point;
		}

		spin_lock(&target_point.dentry->lock);
		if (target_point.dentry->mounted_here) {
			spin_unlock(&target_point.dentry->lock);
			ret = -EBUSY;
			goto out_point;
		}
		spin_unlock(&target_point.dentry->lock);
	}

	mount = kzalloc(sizeof(*mount));
	if (!mount) {
		ret = -ENOMEM;
		goto out_point;
	}

	INIT_LIST_HEAD(&mount->children);
	INIT_LIST_HEAD(&mount->sibling);

	root_dentry = target_fs->mount(target_fs, source, data);
	if (IS_ERR_OR_NULL(root_dentry)) {
		ret = root_dentry ? PTR_ERR(root_dentry) : -EAGAIN;
		goto out_mount;
	}

	mount->mnt_sb = root_dentry->inode->i_sb;
	mount->mnt_root = root_dentry;

	spin_lock(&mount_lock);

	if (!root_mount) {
		mount->mnt_mountpoint = NULL;
		mount->parent = mount;
		root_mount = mount;
		spin_unlock(&mount_lock);
		return SUCCESS;
	}

	// inherits the reference obtained in vfs_walk_path
	mount->mnt_mountpoint = target_point.dentry;
	mount->parent = target_point.mount;
	list_add(&mount->sibling, &target_point.mount->children);

	spin_lock(&target_point.dentry->lock);
	target_point.dentry->mounted_here = mount;
	spin_unlock(&target_point.dentry->lock);

	spin_unlock(&mount_lock);
	return SUCCESS;

out_mount:
	kfree(mount);
out_point:
	if (target_point.dentry) {
		dentry_put(target_point.dentry);
	}
	return ret;
}

int vfs_umount(const char *mountpoint) {
	struct path target_path;
	int err = vfs_walk_path(mountpoint, &target_path);
	if (err != SUCCESS) return err;

	struct mount *mnt = target_path.mount;
	dentry_put(target_path.dentry);

	if (mnt == root_mount) {
		return -EBUSY;
	}

	spin_lock(&mount_lock);
	struct dentry *point = mnt->mnt_mountpoint;
	if (point) {
		spin_lock(&point->lock);
		point->mounted_here = NULL;
	}
	
	int ret = do_umount(mnt);

	if (unlikely(ret != SUCCESS) && point) {
		point->mounted_here = mnt;
		spin_unlock(&point->lock);
	} else if (point) {
		spin_unlock(&point->lock);
		dentry_put(point);
	}

	spin_unlock(&mount_lock);
	return ret;
}

static int copy_mount_data(__user const void *data, void** dest, struct page **out_page){
	struct page *page = page_alloc(0, PG_KERNEL);
	if (!page) return -ENOMEM;

	void* ptr = NULL;

	if(page_is_highmem(page)){
		ptr = kmap(page);
	}else{
		ptr = (void*)page_to_virt(page);
	}

	if(!ptr){
		page_free(page);
		return -ENOMEM;
	}

	const int rem = copy_from_user(ptr, data, PAGE_SIZE);
	if (rem < 0 || rem == PAGE_SIZE) {
		page_free(page);
		return rem < 0 ? rem : -EFAULT;
	}
	memset((char*)ptr + (PAGE_SIZE - rem), 0, rem);

	*dest = ptr;
	*out_page = page;
	
	return SUCCESS;
}

SYSCALL_DEFINE5(mount,
	__user const char *, source, __user const char *, target,
    __user const char *, filesystemtype, unsigned long, mountflags,
    __user const void *, data
){
	char kpath_source[PATH_MAX];
	char kpath_target[PATH_MAX];
	char kvfs_name[32];
	int res;

	if(source){
		res = path_copy_from_user(kpath_source, source, PATH_MAX);
		if (res < 0) return res;
	}else{
		kpath_source[0] = '\0';
	}

	res = path_copy_from_user(kpath_target, target, PATH_MAX);
	if (res < 0) return res;

	res = path_copy_from_user(kvfs_name, filesystemtype, sizeof(kvfs_name));
	if (res < 0) return res;

	void *kdata = NULL;
	struct page *page = NULL;

	if(data){
		res = copy_mount_data(data, &kdata, &page);
		if (res < 0) return res;
	}
	
	res = vfs_mount(kpath_source, kpath_target, kvfs_name, mountflags, kdata);
	
	if(page) {
		if(page_is_highmem(page))
			kunmap(page);

		page_free(page);
	}

	return res;
}

SYSCALL_DEFINE1(umount, __user const char*, mountpath){
	char kpath[PATH_MAX];
	int len = path_copy_from_user(kpath, mountpath, PATH_MAX);
	if (len < 0) return len;

	return vfs_umount(kpath);
}
