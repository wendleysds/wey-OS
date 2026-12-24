#ifndef _SLAB_H
#define _SLAB_H

#include <sync/spinlock.h>
#include <lib/list.h>
#include <stdint.h>
#include <stddef.h>

// Slab allocator for small objects

#define SLAB_SIZES { 8, 16, 32, 64, 128, 256, 512, 1024, 2048 }
#define SLAB_MAX_SIZE 2048

struct slab {
	struct list_head list;
	struct slab_cache *cache;
	struct page *page;
	void *start;
	void *free_list;
	uint32_t free_count;
	uint32_t total_objects;
};

struct slab_cache {
	size_t object_size;
	struct list_head slabs;
	spinlock_t lock;
};

void slab_init();
void *slab_alloc(size_t size);
void slab_free(void *ptr);

#endif
