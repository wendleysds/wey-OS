#ifndef _KERNEL_CLOCK_H
#define _KERNEL_CLOCK_H

#include <sys/types.h>
#include <lib/list.h>
#include <stdbool.h>

#define NSEC_PER_SEC 1000000000ULL
#define CLOCK_SET_MAX_SEC  ((uint64_t)INT64_MAX / NSEC_PER_SEC - 1)

struct task;

struct clocksource {
	const char* name;
	time_ns_t (*read_ns)(void* data);
	void* data;
};

struct clockevent {
	const char* name;
	int (*start_periodic)(void* data, uint32_t hz);
	void (*stop)(void* data);
	void* data;
};

struct sleep_timer {
	struct task *task;
	time_ns_t expires_ns;
	struct list_head list;
	volatile bool expired;
};

int clock_init(void);
void clock_set_time_ns(time_ns_t time_ns);
void clock_set_realtime_ns(time_ns_t time_ns);

tick_t clock_get_ticks(void);
time_ns_t clock_get_monotonic_ns(void);
time_ns_t clock_get_realtime_ns(void);

int clocksource_register(const struct clocksource* source);

int clockevent_register(const struct clockevent* event);
int clockevent_start_periodic(uint32_t hz);
void clockevent_stop(void);

int clockevent_register_listener(void (*handler)(void* data), void* data);
void clockevent_unregister_listener(void (*handler)(void* data), void* data);
void clockevent_fire(void);

time_ns_t clock_deadline_after(time_ns_t ns);
time_ns_t clock_remaining_ns(time_ns_t deadline);

void sleep_timer_arm(struct sleep_timer *st, time_ns_t deadline);
void sleep_timer_cancel(struct sleep_timer *st);

time_ns_t sleep_until(time_ns_t deadline, bool interruptible);

#endif
