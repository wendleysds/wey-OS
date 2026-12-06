#include <kernel/sched.h>
#include <kernel/syscall.h>
#include <kernel/uaccess.h>
#include <fs/vfs.h>
#include <fs/ring.h>
#include <mm/kheap.h>
#include <def/errno.h>

#define PIPE_BUF RING_SIZE

struct pipe {
	struct stream_ring ring;
	atomic_t refs;
};

static inline unsigned int pipe_ring_flags(const struct file *f) {
	return (f->flags & O_NONBLOCK) ? RING_NONBLOCK : 0;
}

static void pipe_free(struct pipe *p){
	ring_destroy(&p->ring);
	kfree(p);
}

static void pipe_put(struct pipe *p){
	if (atomic_dec_and_test(&p->refs))
		pipe_free(p);
}

static ssize_t pipe_read(struct file *file, void *buffer, size_t count, off_t *offset){
	struct pipe *p = file->private_data;
	return ring_read(&p->ring, buffer, count, pipe_ring_flags(file));
}

static ssize_t pipe_write(struct file *file, const void *buffer, size_t count, off_t *offset){
	struct pipe *p = file->private_data;
	return ring_write(&p->ring, buffer, count, pipe_ring_flags(file));
}

static ssize_t pipe_bad_read(struct file *f, void *b, size_t c, off_t *o){
	return -EBADF;
}

static ssize_t pipe_bad_write(struct file *f, const void *b, size_t c, off_t *o){
	return -EBADF;
}

static off_t pipe_lseek(struct file *file, off_t offset, int whence){
	return -ESPIPE;
}

/*
 * Wake the other side *before* dropping the lock: once the lock is gone the
 * peer's release may see `dead` and free the pipe under our feet.
 */
static int pipe_read_release(struct inode *inode, struct file *file){
	struct pipe *p = file->private_data;

	ring_close_reader(&p->ring); /* writers now see EPIPE */
	pipe_put(p);
	return 0;
}

static int pipe_write_release(struct inode *inode, struct file *file){
	struct pipe *p = file->private_data;

	ring_close_writer(&p->ring); /* readers now see EOF */
	pipe_put(p);
	return 0;
}

static const struct file_operations pipe_read_fops = {
	.read    = pipe_read,
	.write   = pipe_bad_write,
	.lseek   = pipe_lseek,
	.release = pipe_read_release,
};

static const struct file_operations pipe_write_fops = {
	.read    = pipe_bad_read,
	.write   = pipe_write,
	.lseek   = pipe_lseek,
	.release = pipe_write_release,
};

static struct pipe *pipe_alloc(void){
	struct pipe *p = kzalloc(sizeof(*p));
	if (!p)
		return NULL;

	if (ring_init(&p->ring, PIPE_BUF) < 0) {
		kfree(p);
		return NULL;
	}

	atomic_set(&p->refs, 2); /* read end + write end */
	return p;
}

static struct file *pipe_file_new(struct pipe *p, unsigned int accmode, unsigned int flags, const struct file_operations *fops){
	struct file *f = kzalloc(sizeof(*f));
	if (!f)
		return NULL;

	spinlock_init(&f->lock);
	atomic_set(&f->refcount, 1);
	f->inode        = NULL;
	f->private_data = p;
	f->flags        = accmode | flags;
	f->f_op         = fops;
	return f;
}

static long do_pipe2(int __user *pipefd, unsigned int flags){
	struct pipe *p;
	struct file *rf, *wf;
	int fds[2];
	long ret;

	if (flags & ~(O_NONBLOCK | O_CLOEXEC))
		return -EINVAL;

	p = pipe_alloc();
	if (!p)
		return -ENOMEM;

	rf = pipe_file_new(p, O_RDONLY, flags, &pipe_read_fops);
	if (!rf) {
		pipe_free(p);
		return -ENOMEM;
	}

	wf = pipe_file_new(p, O_WRONLY, flags, &pipe_write_fops);
	if (!wf) {
		kfree(rf); /* never installed: no release() */
		pipe_free(p);
		return -ENOMEM;
	}

	/*
	 * From here on both files own the pipe. Every error path ends in the
	 * single cleanup below: dropping our creation reference runs release()
	 * on each end, and the last one frees the pipe.
	 */
	fds[0] = task_add_file(current, rf);
	if (fds[0] < 0) {
		ret = fds[0];
		goto out_put;
	}

	fds[1] = task_add_file(current, wf);
	if (fds[1] < 0) {
		ret = fds[1];
		task_remove_file(current, fds[0]);
		goto out_put;
	}

	if (copy_to_user(pipefd, fds, sizeof(fds))) {
		task_remove_file(current, fds[0]);
		task_remove_file(current, fds[1]);
		ret = -EFAULT;
		goto out_put;
	}

	ret = 0;

out_put:
	file_put(rf); /* drop creation ref; the fd table keeps its own */
	file_put(wf);
	return ret;
}

SYSCALL_DEFINE2(pipe2, int __user *, pipefd, unsigned int, flags){
	return do_pipe2(pipefd, flags);
}

SYSCALL_DEFINE1(pipe, int __user *, pipefd){
	return do_pipe2(pipefd, 0);
}
