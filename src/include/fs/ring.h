#ifndef _FS_RING_H
#define _FS_RING_H

#include <sync/spinlock.h>
#include <kernel/wait.h>
#include <sys/types.h>

#define RING_SIZE 4096 // must be power of 2

#define RING_NONBLOCK (1u << 0)
#define RING_NOSIGNAL (1u << 1)

struct stream_ring {
	u8    *buf;
	size_t head;
	size_t tail;
	size_t count;
	size_t atomic_max; // writes <= this are never split (0: none)

	int readers;
	int writers;

	spinlock_t lock;
	struct wait_queue_head rd_wait;
	struct wait_queue_head wr_wait;
};

int  ring_init(struct stream_ring *r, size_t atomic_max);
void ring_destroy(struct stream_ring *r);

ssize_t ring_read(struct stream_ring *r, void *dst, size_t count, unsigned int flags);
ssize_t ring_write(struct stream_ring *r, const void *src, size_t count, unsigned int flags);

void ring_close_reader(struct stream_ring *r);
void ring_close_writer(struct stream_ring *r);

#endif