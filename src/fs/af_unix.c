#include <kernel/uaccess.h>
#include <kernel/syscall.h>
#include <kernel/sched.h>
#include <fs/ring.h>
#include <fs/fdtable.h>
#include <fs/vfs.h>
#include <mm/kheap.h>
#include <lib/assert.h>
#include <def/errno.h>

#include <uapi/sys/socket.h>

#define SOCK_TYPE_MASK 0xF

ASSERT_STATIC(SOCK_NONBLOCK == O_NONBLOCK, "SOCK_NONBLOCK must equal O_NONBLOCK");
ASSERT_STATIC(SOCK_CLOEXEC == O_CLOEXEC, "SOCK_CLOEXEC must equal O_CLOEXEC");

struct unix_pair {
	struct stream_ring ring[2];
	atomic_t refs;
};

struct unix_end {
	struct unix_pair *pair;
	struct stream_ring *tx;
	struct stream_ring *rx;
	spinlock_t lock;
	int rd_shut;
	int wr_shut;
};

static const struct file_operations unix_stream_fops;

static inline unsigned int unix_ring_flags(const struct file *f) {
	return (f->flags & O_NONBLOCK) ? RING_NONBLOCK : 0;
}

static void unix_pair_free(struct unix_pair *pr) {
	ring_destroy(&pr->ring[0]);
	ring_destroy(&pr->ring[1]);
	kfree(pr);
}

static ssize_t unix_read(struct file *file, void *buffer, size_t count, off_t *offset) {
	struct unix_end *e = file->private_data;
	return ring_read(e->rx, buffer, count, unix_ring_flags(file));
}

static ssize_t unix_write(struct file *file, const void *buffer, size_t count, off_t *offset) {
	struct unix_end *e = file->private_data;
	return ring_write(e->tx, buffer, count, unix_ring_flags(file));
}

static off_t unix_lseek(struct file *file, off_t offset, int whence) {
	return -ESPIPE;
}

static void unix_end_shut(struct unix_end *e, int rd, int wr) {
	int close_rd, close_wr;

	spin_lock(&e->lock);
	close_rd = rd && !e->rd_shut;
	close_wr = wr && !e->wr_shut;
	if (close_rd) e->rd_shut = 1;
	if (close_wr) e->wr_shut = 1;
	spin_unlock(&e->lock);

	if (close_wr)
		ring_close_writer(e->tx); /* peer's reads see EOF */
	if (close_rd)
		ring_close_reader(e->rx); /* peer's writes see EPIPE */
}

static int unix_release(struct inode *inode, struct file *file) {
	struct unix_end *e = file->private_data;
	struct unix_pair *pr = e->pair;

	unix_end_shut(e, 1, 1);
	kfree(e);

	/* after the last ring operation of this endpoint */
	if (atomic_dec_and_test(&pr->refs))
		unix_pair_free(pr);
	return 0;
}

static const struct file_operations unix_stream_fops = {
	.read    = unix_read,
	.write   = unix_write,
	.lseek   = unix_lseek,
	.release = unix_release,
};

static struct unix_pair *unix_pair_alloc(void) {
	struct unix_pair *pr = kzalloc(sizeof(*pr));
	if (!pr)
		return NULL;

	if (ring_init(&pr->ring[0], 0) < 0) {
		kfree(pr);
		return NULL;
	}

	if (ring_init(&pr->ring[1], 0) < 0) {
		ring_destroy(&pr->ring[0]);
		kfree(pr);
		return NULL;
	}

	atomic_set(&pr->refs, 2);
	return pr;
}

static struct file *unix_file_new(struct unix_pair *pr, int idx, unsigned int flags) {
	struct unix_end *e = kzalloc(sizeof(*e));
	if (!e)
		return NULL;

	struct file *f = kzalloc(sizeof(*f));
	if (!f) {
		kfree(e);
		return NULL;
	}

	e->pair = pr;
	e->tx   = &pr->ring[idx];
	e->rx   = &pr->ring[idx ^ 1];
	spinlock_init(&e->lock);

	f->inode        = NULL;
	f->private_data = e;
	f->flags        = O_RDWR | flags;
	f->f_op         = &unix_stream_fops;
	atomic_set(&f->refcount, 1);
	spinlock_init(&f->lock);

	return f;
}

static void unix_file_discard(struct file *f) {
	kfree(f->private_data);
	kfree(f);
}

SYSCALL_DEFINE4(socketpair,
	int, domain,
	int, type,
	int, protocol,
	__user int *, sv
) {
	struct unix_pair *pr;
	struct file *f0, *f1;
	int fds[2];
	long ret;

	if (domain != AF_UNIX)
		return -EAFNOSUPPORT;

	if (type & ~(SOCK_TYPE_MASK | SOCK_NONBLOCK | SOCK_CLOEXEC))
		return -EINVAL;

	if ((type & SOCK_TYPE_MASK) != SOCK_STREAM)
		return -ESOCKTNOSUPPORT;

	if (protocol != 0)
		return -EPROTONOSUPPORT;

	unsigned int flags = type & (SOCK_NONBLOCK | SOCK_CLOEXEC);

	pr = unix_pair_alloc();
	if (!pr)
		return -ENOMEM;

	f0 = unix_file_new(pr, 0, flags);
	if (!f0) {
		unix_pair_free(pr);
		return -ENOMEM;
	}

	f1 = unix_file_new(pr, 1, flags);
	if (!f1) {
		unix_file_discard(f0);
		unix_pair_free(pr);
		return -ENOMEM;
	}

	fds[0] = task_add_file(current, f0);
	if (fds[0] < 0) {
		ret = fds[0];
		goto out_put;
	}

	fds[1] = task_add_file(current, f1);
	if (fds[1] < 0) {
		ret = fds[1];
		task_remove_file(current, fds[0]);
		goto out_put;
	}

	if (copy_to_user(sv, fds, sizeof(fds))) {
		task_remove_file(current, fds[0]);
		task_remove_file(current, fds[1]);
		ret = -EFAULT;
		goto out_put;
	}

	ret = 0;

out_put:
	file_put(f0);
	file_put(f1);
	return ret;
}

SYSCALL_DEFINE2(shutdown, int, fd, int, how) {
	struct file *f = file_table_get_file(current->files, fd);
	if (!f)
		return -EBADF;

	if (f->f_op != &unix_stream_fops) {
		file_put(f);
		return -ENOTSOCK;
	}

	if (how != SHUT_RD && how != SHUT_WR && how != SHUT_RDWR) {
		file_put(f);
		return -EINVAL;
	}

	unix_end_shut(f->private_data,
		how == SHUT_RD || how == SHUT_RDWR,
		how == SHUT_WR || how == SHUT_RDWR
	);

	file_put(f);
	return 0;
}
