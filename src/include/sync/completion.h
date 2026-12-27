#ifndef _COMPLETION_H
#define _COMPLETION_H

#include <kernel/wait_event.h>

struct completion {
	volatile int done;
	struct wait_queue_head wait;
};

static inline void init_completion(struct completion *c){
	c->done = 0;
	wait_queue_head_init(&c->wait);
}

static inline void complete(struct completion *c){
	c->done = 1;
	wake_up_all(&c->wait);
}

static inline void wait_for_completion(struct completion *c){
	wait_event(&c->wait, c->done);
}

#endif
