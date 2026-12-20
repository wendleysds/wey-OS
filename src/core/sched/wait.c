#include <kernel/sched.h>
#include <kernel/clock.h>
#include <lib/assert.h>
#include <def/errno.h>

int __wake_up(struct wait_queue_head *head, int count) {
	unsigned long flags;
	int start = count;

	spin_lock_irqsave(&head->lock, &flags);
	if (list_empty(&head->entries)){
		goto out;
		return count;
	}

	struct wait_queue_entry *curr, *next;
	curr = list_first_entry(&head->entries, struct wait_queue_entry, nodes);
	list_for_each_entry_safe_from(curr, next, &head->entries, nodes) {
		BUG_ON(!curr->callback);

		int ret = curr->callback(curr);
		if (ret < 0) break;
		if (ret && !--count) break;
	}

out:
	spin_unlock_irqrestore(&head->lock, &flags);
	return start - count; // remaining
}

void wait_queue_add(struct wait_queue_head *head, struct wait_queue_entry *new_entry) {
	unsigned long flags;

	spin_lock_irqsave(&head->lock, &flags);
	list_add_tail(&new_entry->nodes, &head->entries);
	spin_unlock_irqrestore(&head->lock, &flags);
}

void wait_queue_remove(struct wait_queue_head *head, struct wait_queue_entry *entry){
	unsigned long flags;

	spin_lock_irqsave(&head->lock, &flags);
	list_remove(&entry->nodes);
	spin_unlock_irqrestore(&head->lock, &flags);
}

static inline void wait_finish(struct wait_queue_head *wq, struct wait_queue_entry *w){
	task_set_running(current);
	wait_queue_remove(wq, w);
}

static int64_t __wait_event_timeout(struct wait_queue_head *wq, bool cond, time_ns_t timeout_ns, bool intr) {
	int64_t ret;
	struct wait_queue_entry queue;
	struct sleep_timer timer;

	const time_ns_t deadline = clock_deadline_after(timeout_ns);
	wait_queue_entry_init(&queue, current, task_default_wakeup);
	wait_queue_add((wq), &queue);
	sleep_timer_arm(&timer, deadline);

	for (;;) {
		if (intr) task_sleep_interruptible(current);
		else      task_sleep_uninterruptible(current);
		if (cond) {
			ret = (int64_t)(clock_remaining_ns(deadline) ?: 1);
			break;
		}
		if (timer.expired) { ret = 0; break; }
		if ((intr) && has_signal_pending(current)) {
			ret = -EINTR;
			break;
		}
		schedule();
	}
	sleep_timer_cancel(&timer);
	wait_finish((wq), &queue);
	return ret;
}

void wait_event(struct wait_queue_head *wq, bool cond) {
	struct wait_queue_entry queue;
	if (cond) return;
	wait_queue_entry_init(&queue, current, task_default_wakeup);
	wait_queue_add((wq), &queue);
	for (;;) {
		task_sleep_uninterruptible(current);
		if (cond) break;
		schedule();
	}
	wait_finish((wq), &queue);
}

int64_t wait_event_timeout(struct wait_queue_head *wq, bool cond, time_ns_t timeout_ns){
	return __wait_event_timeout(wq, cond, timeout_ns, 0);
}

int64_t wait_event_interruptible_timeout(struct wait_queue_head *wq, bool cond, time_ns_t timeout_ns){
	return __wait_event_timeout(wq, cond, timeout_ns, 1);
}
