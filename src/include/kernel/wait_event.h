#ifndef _WAIT_EVENT_H
#define _WAIT_EVENT_H

#include <kernel/sched.h>
#include <kernel/clock.h>
#include <def/errno.h>

static inline void __wait_finish(struct wait_queue_head *wq, struct wait_queue_entry *w){
	task_set_running(current);
	wait_queue_remove(wq, w);
}

#define wait_event(wq, cond) do {                                    \
	struct wait_queue_entry __w;                                     \
	if (cond) break;                                                 \
	wait_queue_entry_init(&__w, current, task_default_wakeup);       \
	wait_queue_add((wq), &__w);                                      \
	for (;;) {                                                       \
		task_sleep_uninterruptible(current);                         \
		if (cond) break;                                             \
		schedule();                                                  \
	}                                                                \
	__wait_finish((wq), &__w);                                       \
} while (0)

#define ___wait_event_timeout(wq, cond, timeout_ns, intr) ({         \
	int64_t __ret;                                                   \
	struct wait_queue_entry __w;                                     \
	struct sleep_timer __st;                                         \
	const time_ns_t __dl = clock_deadline_after(timeout_ns);         \
	wait_queue_entry_init(&__w, current, task_default_wakeup);       \
	wait_queue_add((wq), &__w);                                      \
	sleep_timer_arm(&__st, __dl);                                    \
	for (;;) {                                                       \
		if (intr) task_sleep_interruptible(current);                 \
		else      task_sleep_uninterruptible(current);               \
		if (cond) {                                                  \
			__ret = (int64_t)(clock_remaining_ns(__dl) ?: 1);        \
			break;                                                   \
		}                                                            \
		if (__st.expired) { __ret = 0; break; }                      \
		if ((intr) && has_signal_pending(current)) {                 \
			__ret = -EINTR;                                          \
			break;                                                   \
		}                                                            \
		schedule();                                                  \
	}                                                                \
	sleep_timer_cancel(&__st);                                       \
	__wait_finish((wq), &__w);                                       \
	__ret;                                                           \
})

#define wait_event_timeout(wq, cond, ns) \
	___wait_event_timeout(wq, cond, ns, 0)

#define wait_event_interruptible_timeout(wq, cond, ns) \
	___wait_event_timeout(wq, cond, ns, 1)

#endif