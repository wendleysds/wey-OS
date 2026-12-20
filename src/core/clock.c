#include <kernel/clock.h>
#include <kernel/syscall.h>
#include <kernel/uaccess.h>
#include <kernel/sched.h>
#include <def/errno.h>
#include <lib/div64.h>

extern int arch_setup_clock(void);

/*
 * TODO:
 * Make SMP-safe readings.
 * Callbacks currently run under clockevent_lock.
 */

static volatile tick_t clock_ticks;
static volatile time_ns_t clock_monotonic_ns;
static volatile int64_t clock_realtime_offset_ns;
static time_ns_t clock_tick_ns;
static time_ns_t clock_tick_ns_remainder;
static time_ns_t clock_remainder_accum;
static uint32_t clock_hz;

static spinlock_t clockevent_lock;
static spinlock_t clocksource_lock;

static LIST_HEAD(sleep_timers);
static DEFINE_SPINLOCK(sleep_timers_lock);

struct clockevent_listener {
	void (*handler)(void* data);
	void* data;
	struct list_head node;
};

static LIST_HEAD(clockevent_listeners);
static const struct clockevent* current_clockevent;
static const struct clocksource* current_clocksource;

static time_ns_t _clocksource_read_default(void* data){
	return clock_monotonic_ns;
}

static const struct clocksource default_clocksource = {
	.name = "software-tick",
	.read_ns = _clocksource_read_default,
	.data = 0x0,
};

int __init clock_init(void){
	spinlock_init(&clockevent_lock);
	spinlock_init(&clocksource_lock);

	clock_tick_ns = NSEC_PER_SEC;
	clock_tick_ns_remainder = do_div(clock_tick_ns, TIMER_FREQUENCY_HZ);
	clock_remainder_accum = 0;
	clock_hz = TIMER_FREQUENCY_HZ;
	clock_ticks = 0;
	clock_monotonic_ns = 0;
	clock_realtime_offset_ns = 0;
	current_clocksource = &default_clocksource;
	current_clockevent = 0x0;

	int ret = arch_setup_clock();
	if(ret < 0){
		return ret;
	}

	return SUCCESS;
}

void clock_set_realtime_ns(time_ns_t time_ns){
	int64_t mono = (int64_t)clock_get_monotonic_ns();
	clock_realtime_offset_ns = (int64_t)time_ns - mono;
}

static void clock_tick(void){
	clock_ticks++;
	clock_monotonic_ns += clock_tick_ns;

	if(clock_tick_ns_remainder){
		clock_remainder_accum += clock_tick_ns_remainder;

		if(clock_remainder_accum >= clock_hz){
			clock_monotonic_ns++;
			clock_remainder_accum -= clock_hz;
		}
	}
}

time_ns_t clock_get_resolution_ns(void){
	if(current_clocksource == &default_clocksource)
		return clock_tick_ns ? clock_tick_ns : 1;

	return 1;
}

tick_t clock_get_ticks(void){
	return clock_ticks;
}

time_ns_t clock_get_monotonic_ns(void){
	const struct clocksource* source = current_clocksource;
	if(!source){
		return clock_monotonic_ns;
	}

	return source->read_ns(source->data);
}

time_ns_t clock_get_realtime_ns(void)
{
    return (time_ns_t)(
        (int64_t)clock_get_monotonic_ns() +
        clock_realtime_offset_ns
    );
}

int clocksource_register(const struct clocksource* source){
	if(!source || !source->read_ns){
		return -EINVAL;
	}

	spin_lock(&clocksource_lock);
	current_clocksource = source;
	spin_unlock(&clocksource_lock);

	return SUCCESS;
}

int clockevent_register(const struct clockevent* event){
	if(!event || !event->start_periodic){
		return -EINVAL;
	}

	spin_lock(&clockevent_lock);
	current_clockevent = event;
	spin_unlock(&clockevent_lock);

	return SUCCESS;
}

int clockevent_start_periodic(uint32_t hz){
	const struct clockevent* event = current_clockevent;
	if(!event || !event->start_periodic){
		return -EINVAL;
	}

	return event->start_periodic(event->data, hz);
}

void clockevent_stop(void){
	const struct clockevent* event = current_clockevent;
	if(event && event->stop){
		event->stop(event->data);
	}
}

int clockevent_register_listener(void (*handler)(void* data), void* data){
	if(!handler){
		return -EINVAL;
	}

	struct clockevent_listener* listener = kmalloc(sizeof(*listener));
	if(!listener){
		return -ENOMEM;
	}

	listener->handler = handler;
	listener->data = data;
	INIT_LIST_HEAD(&listener->node);

	spin_lock(&clockevent_lock);
	list_add_tail(&listener->node, &clockevent_listeners);
	spin_unlock(&clockevent_lock);

	return SUCCESS;
}

void clockevent_unregister_listener(void (*handler)(void* data), void* data){
	if(!handler)
		return;

	struct clockevent_listener *listener, *tmp;

	spin_lock(&clockevent_lock);
	list_for_each_entry_safe(listener, tmp, &clockevent_listeners, node){
		if(listener->handler == handler && listener->data == data){
			list_remove(&listener->node);
			kfree(listener);
			break;
		}
	}
	spin_unlock(&clockevent_lock);
}

static void sleep_timers_check(void){
	time_ns_t now = clock_get_monotonic_ns();
	struct sleep_timer *st, *tmp;

	spin_lock(&sleep_timers_lock);
	list_for_each_entry_safe(st, tmp, &sleep_timers, list){
		if(now < st->expires_ns)
			continue;

		st->expired = true;
		list_remove(&st->list);

		if (st->task->state == TASK_INTERRUPTIBLE ||
		    st->task->state == TASK_BLOCKED)
			task_wakeup(st->task);
	}
	spin_unlock(&sleep_timers_lock);
}

time_ns_t clock_deadline_after(time_ns_t ns){
	time_ns_t now = clock_get_monotonic_ns();
	return (ns > UINT64_MAX - now) ? UINT64_MAX : now + ns;
}

time_ns_t clock_remaining_ns(time_ns_t deadline){
	time_ns_t now = clock_get_monotonic_ns();
	return deadline > now ? deadline - now : 0;
}

void sleep_timer_arm(struct sleep_timer *st, time_ns_t deadline){
	unsigned long flags;

	st->task = current;
	st->expires_ns = deadline;
	st->expired = false;
	INIT_LIST_HEAD(&st->list);

	if (clock_get_monotonic_ns() >= deadline) {
		st->expired = true;
		return;
	}

	spin_lock_irqsave(&sleep_timers_lock, &flags);
	list_add_tail(&st->list, &sleep_timers);
	spin_unlock_irqrestore(&sleep_timers_lock, &flags);
}

void sleep_timer_cancel(struct sleep_timer *st){
	unsigned long flags;

	spin_lock_irqsave(&sleep_timers_lock, &flags);
	list_remove(&st->list);
	spin_unlock_irqrestore(&sleep_timers_lock, &flags);
}

time_ns_t sleep_until(time_ns_t deadline, bool interruptible){
	struct sleep_timer st;

	sleep_timer_arm(&st, deadline);

	for (;;) {
		if (interruptible) task_sleep_interruptible(current);
		else               task_sleep_uninterruptible(current);

		if (st.expired)
			break;
		if (interruptible && has_signal_pending(current))
			break;

		schedule();
	}

	sleep_timer_cancel(&st);
	task_set_running(current);

	return clock_remaining_ns(deadline);
}

void clockevent_fire(void){
	struct list_head *pos, *next;

	clock_tick();
	sleep_timers_check();

	spin_lock(&clockevent_lock);
	for(pos = clockevent_listeners.next; pos != &clockevent_listeners; pos = next){
		next = pos->next;
		struct clockevent_listener* listener = list_entry(pos, struct clockevent_listener, node);
		listener->handler(listener->data);
	}
	spin_unlock(&clockevent_lock);
}

SYSCALL_DEFINE2(clock_gettime, clockid_t, clockid, __user struct timespec *, ts){
	struct timespec ktm;
	time_ns_t nsec;

	switch(clockid){
	case CLOCK_REALTIME:
		nsec = clock_get_realtime_ns();
		break;
	case CLOCK_MONOTONIC:
		nsec = clock_get_monotonic_ns();
		break;
	default:
		return -EINVAL;
	}

	uint32_t rem = do_div(nsec, NSEC_PER_SEC);
	ktm.tv_sec  = (time_t)nsec;
	ktm.tv_nsec = (long)rem; 

	if(copy_to_user(ts, &ktm, sizeof(ktm)) != 0)
		return -EFAULT;

	return 0;
}

SYSCALL_DEFINE2(clock_getres, clockid_t, clockid, __user struct timespec *, res){
    struct timespec ktm;
    time_ns_t nsec;

    switch(clockid){
    case CLOCK_REALTIME:
    case CLOCK_MONOTONIC:
        nsec = clock_get_resolution_ns();
        break;
    default:
        return -EINVAL;
    }

    if(!res)
        return 0;

    uint32_t rem = do_div(nsec, NSEC_PER_SEC);
    ktm.tv_sec  = (time_t)nsec;
    ktm.tv_nsec = (long)rem;

    if(copy_to_user(res, &ktm, sizeof(ktm)) != 0)
        return -EFAULT;

    return 0;
}

SYSCALL_DEFINE2(clock_settime, clockid_t, clockid, __user const struct timespec *, ts){
    struct timespec ktm;

    if(clockid != CLOCK_REALTIME)
        return -EINVAL;

    if(copy_from_user(&ktm, ts, sizeof(ktm)) != 0)
        return -EFAULT;

    if(ktm.tv_sec < 0 || ktm.tv_nsec < 0 || ktm.tv_nsec >= NSEC_PER_SEC)
        return -EINVAL;

    if((uint64_t)ktm.tv_sec > CLOCK_SET_MAX_SEC)
        return -EINVAL;

    time_ns_t ns = (time_ns_t)ktm.tv_sec * NSEC_PER_SEC + (time_ns_t)ktm.tv_nsec;

    clock_set_realtime_ns(ns);
    return 0;
}

SYSCALL_DEFINE2(nanosleep, __user const struct timespec *, duration, __user struct timespec *, rem){
	struct timespec kreq;

	if(!duration)
		return -EFAULT;

	if(copy_from_user(&kreq, duration, sizeof(kreq)) != 0)
		return -EFAULT;

	if(kreq.tv_sec < 0 || kreq.tv_nsec < 0 || kreq.tv_nsec >= NSEC_PER_SEC)
		return -EINVAL;

	if((uint64_t)kreq.tv_sec > CLOCK_SET_MAX_SEC)
		return -EINVAL;

	if(kreq.tv_sec == 0 && kreq.tv_nsec == 0)
		return 0;

	const time_ns_t duration_ns = (time_ns_t)kreq.tv_sec * NSEC_PER_SEC + (time_ns_t)kreq.tv_nsec;
	time_ns_t left = sleep_until(clock_deadline_after(duration_ns), true);

	if (!left)
		return 0;

	if (rem) {
		const uint32_t rem_nsec = do_div(left, NSEC_PER_SEC);
		struct timespec krem = {
			.tv_sec  = (time_t)left,
			.tv_nsec = (long long)rem_nsec,
		};
		(void)copy_to_user(rem, &krem, sizeof(krem));
	}

	return -EINTR;
}