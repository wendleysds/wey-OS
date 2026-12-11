#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define ALIGNMENT 16
#define PAGE_SIZE 4096

#define ALIGN_UP(x, a) ((x) + (a - 1)) & ~(size_t)(a - 1)

#define MMAP_THRESHOLD (128 * 1024)
#define MIN_SPLIT_SIZE 32

#define FLAG_USED 0x1
#define FLAG_MMAP 0x2

struct block_header {
    size_t size;
    size_t flags;
    struct block_header *prev;
    struct block_header *next;
} __attribute__((aligned(ALIGNMENT)));

#define HEADER_SIZE sizeof(struct block_header)

static struct block_header *heap_head = NULL;
static struct block_header *heap_tail = NULL;

static inline struct block_header *ptr_to_header(void *ptr) {
    return (struct block_header *)((uintptr_t)ptr - HEADER_SIZE);
}

static inline void *header_to_ptr(struct block_header *hdr) {
    return (void *)((uintptr_t)hdr + HEADER_SIZE);
}

static void coalesce_next(struct block_header *hdr) {
    struct block_header *next = hdr->next;
    if (next && !(next->flags & FLAG_USED)) {
        hdr->size += HEADER_SIZE + next->size;
        hdr->next = next->next;
        if (next->next) {
            next->next->prev = hdr;
        } else {
            heap_tail = hdr;
        }
    }
}

static void split_block(struct block_header *hdr, size_t needed) {
    if (hdr->size >= needed + HEADER_SIZE + MIN_SPLIT_SIZE) {
        struct block_header *rem =
            (struct block_header *)((uintptr_t)header_to_ptr(hdr) + needed);

        rem->size  = hdr->size - needed - HEADER_SIZE;
        rem->flags = 0;
        rem->prev  = hdr;
        rem->next  = hdr->next;

        if (hdr->next) {
            hdr->next->prev = rem;
        } else {
            heap_tail = rem;
        }

        hdr->size = needed;
        hdr->next = rem;
    }
}

static struct block_header *expand_heap(size_t needed) {
    if (!heap_head) {
        void *cur = sbrk(0);
        if (cur == (void *)-1) {
            return NULL;
        }
        uintptr_t addr = (uintptr_t)cur;
        uintptr_t aligned = ALIGN_UP(addr, ALIGNMENT);
        if (aligned > addr) {
            if (sbrk((intptr_t)(aligned - addr)) == (void *)-1) {
                return NULL;
            }
        }
    }

    size_t total_req = ALIGN_UP(HEADER_SIZE + needed, PAGE_SIZE);
    void *mem = sbrk((intptr_t)total_req);
    if (mem == (void *)-1) {
        return NULL;
    }

    struct block_header *hdr = (struct block_header *)mem;
    hdr->size  = total_req - HEADER_SIZE;
    hdr->flags = 0;
    hdr->prev  = heap_tail;
    hdr->next  = NULL;

    if (heap_tail) {
        heap_tail->next = hdr;
    } else {
        heap_head = hdr;
    }
    heap_tail = hdr;

    if (hdr->prev && !(hdr->prev->flags & FLAG_USED)) {
        hdr = hdr->prev;
        coalesce_next(hdr);
    }

    return hdr;
}

static void shrink_heap_if_possible(void) {
    if (!heap_tail || (heap_tail->flags & FLAG_USED)) {
        return;
    }

    size_t free_bytes = HEADER_SIZE + heap_tail->size;
    if (free_bytes < PAGE_SIZE * 2) {
        return;
    }

    size_t release = (free_bytes - PAGE_SIZE) & ~(size_t)(PAGE_SIZE - 1);
    if (release == 0) {
        return;
    }

    if (sbrk(-(intptr_t)release) != (void *)-1) {
        heap_tail->size -= release;
    }
}

static void *alloc_mmap(size_t needed) {
    size_t total = ALIGN_UP(HEADER_SIZE + needed, PAGE_SIZE);

    void *mem = mmap(
        NULL, total, 
        PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS, 
        -1, 0
    );

    if (mem == MAP_FAILED) {
        return NULL;
    }

    struct block_header *hdr = (struct block_header *)mem;
    hdr->size  = total - HEADER_SIZE;
    hdr->flags = FLAG_USED | FLAG_MMAP;
    hdr->prev  = NULL;
    hdr->next  = NULL;

    return header_to_ptr(hdr);
}

void *malloc(size_t size) {
    if (size == 0) {
        return NULL;
    }

    size_t needed = ALIGN_UP(size, ALIGNMENT);

    if (needed >= MMAP_THRESHOLD) {
        return alloc_mmap(needed);
    }

    struct block_header *curr = heap_head;
    while (curr) {
        if (!(curr->flags & FLAG_USED) && curr->size >= needed) {
            split_block(curr, needed);
            curr->flags |= FLAG_USED;
            return header_to_ptr(curr);
        }
        curr = curr->next;
    }

    struct block_header *fresh = expand_heap(needed);
    if (!fresh) {
        return NULL;
    }

    split_block(fresh, needed);
    fresh->flags |= FLAG_USED;
    return header_to_ptr(fresh);
}

void free(void *ptr) {
    if (!ptr) {
        return;
    }

    struct block_header *hdr = ptr_to_header(ptr);

    if (hdr->flags & FLAG_MMAP) {
        size_t total = HEADER_SIZE + hdr->size;
        munmap(hdr, total);
        return;
    }

    if (!(hdr->flags & FLAG_USED)) {
        return;
    }

    hdr->flags &= ~FLAG_USED;

    coalesce_next(hdr);
    if (hdr->prev && !(hdr->prev->flags & FLAG_USED)) {
        hdr = hdr->prev;
        coalesce_next(hdr);
    }

    shrink_heap_if_possible();
}

void *realloc(void *ptr, size_t nsize) {
    if (!ptr) {
        return malloc(nsize);
    }
    if (nsize == 0) {
        free(ptr);
        return NULL;
    }

    struct block_header *hdr = ptr_to_header(ptr);
    size_t needed = ALIGN_UP(nsize, ALIGNMENT);

    if (hdr->size >= needed) {
        if (!(hdr->flags & FLAG_MMAP)) {
            split_block(hdr, needed);
            if (hdr->next && !(hdr->next->flags & FLAG_USED)) {
                coalesce_next(hdr->next);
                shrink_heap_if_possible();
            }
        }
        return ptr;
    }

    if (!(hdr->flags & FLAG_MMAP)) {
        if (hdr->next && !(hdr->next->flags & FLAG_USED) &&
            (hdr->size + HEADER_SIZE + hdr->next->size) >= needed) {
            coalesce_next(hdr);
            split_block(hdr, needed);
            return ptr;
        }
        if (hdr == heap_tail) {
            size_t deficit = needed - hdr->size;
            size_t grow = ALIGN_UP(deficit, PAGE_SIZE);
            if (sbrk((intptr_t)grow) != (void *)-1) {
                hdr->size += grow;
                split_block(hdr, needed);
                return ptr;
            }
        }
    }

    void *new_ptr = malloc(nsize);
    if (!new_ptr) {
        return NULL;
    }

    size_t copy_size = (hdr->size < nsize) ? hdr->size : nsize;
    memcpy(new_ptr, ptr, copy_size);
    free(ptr);
    return new_ptr;
}

void *calloc(size_t nmemb, size_t size) {
    if (nmemb != 0 && size > (size_t)-1 / nmemb) {
        return NULL;
    }

    size_t total = nmemb * size;
    if (total == 0) {
        return NULL;
    }

    size_t needed = ALIGN_UP(total, ALIGNMENT);
    if (needed >= MMAP_THRESHOLD) {
        return alloc_mmap(needed);
    }

    void *p = malloc(total);
    if (p) {
        memset(p, 0, total);
    }
    return p;
}
