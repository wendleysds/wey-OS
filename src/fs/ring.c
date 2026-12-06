#include <fs/ring.h>
#include <kernel/sched.h>
#include <kernel/signal.h>
#include <mm/kheap.h>
#include <lib/string.h>
#include <def/errno.h>

static inline size_t ring_min(size_t a, size_t b)
{
	return a < b ? a : b;
}

int ring_init(struct stream_ring *r, size_t atomic_max)
{
	memset(r, 0, sizeof(*r));

	r->buf = kmalloc(RING_SIZE);
	if (!r->buf)
		return -ENOMEM;

	r->atomic_max = atomic_max;
	r->readers = 1;
	r->writers = 1;
	spinlock_init(&r->lock);
	wait_queue_head_init(&r->rd_wait);
	wait_queue_head_init(&r->wr_wait);
	return 0;
}

void ring_destroy(struct stream_ring *r)
{
	kfree(r->buf);
	r->buf = NULL;
}

/* Caller hold lock */
static size_t ring_pull(struct stream_ring *r, u8 *dst, size_t want)
{
	size_t n     = ring_min(want, r->count);
	size_t first = ring_min(n, RING_SIZE - r->tail);

	memcpy(dst, r->buf + r->tail, first);
	memcpy(dst + first, r->buf, n - first);

	r->tail   = (r->tail + n) & (RING_SIZE - 1);
	r->count -= n;
	return n;
}

/* Caller hold lock */
static size_t ring_push(struct stream_ring *r, const u8 *src, size_t want)
{
	size_t n     = ring_min(want, RING_SIZE - r->count);
	size_t first = ring_min(n, RING_SIZE - r->head);

	memcpy(r->buf + r->head, src, first);
	memcpy(r->buf, src + first, n - first);

	r->head   = (r->head + n) & (RING_SIZE - 1);
	r->count += n;
	return n;
}

/* Called with r->lock held; returns with it released. */
static void ring_sleep(struct stream_ring *r)
{
	task_sleep_interruptible(current);
	spin_unlock(&r->lock);
	schedule();
}

ssize_t ring_read(struct stream_ring *r, void *dst, size_t count, unsigned int flags)
{
	struct wait_queue_entry wait;
	ssize_t ret;

	if (count == 0)
		return 0;

	wait_queue_entry_init(&wait, current, task_default_wakeup);
	wait_queue_add(&r->rd_wait, &wait);

	while(1) {
		spin_lock(&r->lock);

		if (r->count > 0) {
			ret = (ssize_t)ring_pull(r, dst, count);
			spin_unlock(&r->lock);
			wake_up_all(&r->wr_wait);
			break;
		}

		/* drained, and nobody can write (or we shut down reading): EOF */
		if (r->writers == 0 || r->readers == 0) {
			spin_unlock(&r->lock);
			ret = 0;
			break;
		}

		if (flags & RING_NONBLOCK) {
			spin_unlock(&r->lock);
			ret = -EAGAIN;
			break;
		}

		if (has_signal_pending(current)) {
			spin_unlock(&r->lock);
			ret = -EINTR;
			break;
		}

		ring_sleep(r);
	}

	wait_queue_remove(&r->rd_wait, &wait);
	return ret;
}

ssize_t ring_write(struct stream_ring *r, const void *src, size_t count, unsigned int flags)
{
	const u8 *p = src;
	struct wait_queue_entry wait;
	size_t total = 0;
	ssize_t ret = 0;
	int broken = 0;

	if (count == 0)
		return 0;

	wait_queue_entry_init(&wait, current, task_default_wakeup);
	wait_queue_add(&r->wr_wait, &wait);

	while (total < count) {
		/* Atomic writes: wait until the whole thing fits. */
		size_t need = (r->atomic_max && count <= r->atomic_max) ? count : 1;

		spin_lock(&r->lock);

		/* no reader left, or we shut down writing */
		if (r->readers == 0 || r->writers == 0) {
			spin_unlock(&r->lock);
			broken = 1;
			ret = total ? (ssize_t)total : -EPIPE;
			break;
		}

		if (RING_SIZE - r->count >= need) {
			total += ring_push(r, p + total, count - total);
			spin_unlock(&r->lock);
			wake_up_all(&r->rd_wait);
			continue;
		}

		if (flags & RING_NONBLOCK) {
			spin_unlock(&r->lock);
			ret = total ? (ssize_t)total : -EAGAIN;
			break;
		}

		if (has_signal_pending(current)) {
			spin_unlock(&r->lock);
			ret = total ? (ssize_t)total : -EINTR;
			break;
		}

		ring_sleep(r);
	}

	if (total == count)
		ret = (ssize_t)total;

	wait_queue_remove(&r->wr_wait, &wait);

	if (broken && !(flags & RING_NOSIGNAL))
		send_signal(current, SIGPIPE);

	return ret;
}

/*
 * Both queues are woken under the lock: once the owner drops its reference
 * the ring may be freed, so we must not touch it after unlocking.
 */
void ring_close_reader(struct stream_ring *r)
{
	spin_lock(&r->lock);
	r->readers--;
	wake_up_all(&r->wr_wait);
	wake_up_all(&r->rd_wait);
	spin_unlock(&r->lock);
}

void ring_close_writer(struct stream_ring *r)
{
	spin_lock(&r->lock);
	r->writers--;
	wake_up_all(&r->rd_wait);
	wake_up_all(&r->wr_wait);
	spin_unlock(&r->lock);
}