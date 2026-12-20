#ifndef _WAIT_EVENT_H
#define _WAIT_EVENT_H

#include <kernel/wait.h>

void wait_event(struct wait_queue_head *wq, bool cond);
int64_t wait_event_timeout(struct wait_queue_head *wq, bool cond, time_ns_t timeout_ns);
int64_t wait_event_interruptible_timeout(struct wait_queue_head *wq, bool cond, time_ns_t timeout_ns);

#endif
