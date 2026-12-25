#include <kernel/clock.h>
#include <kernel/sched.h>
#include <sync/spinlock.h>
#include <def/compile.h>
#include <def/errno.h>
#include <lib/string.h>
#include <mm/kheap.h>

#include <lib/assert.h>

static LIST_HEAD(_readyQueue);
static LIST_HEAD(_terminateQueue);

static DEFINE_SPINLOCK(scheduler_spinlock);
static volatile uint8_t scheduling = 0;
volatile int need_resched = 0;

static struct task idle_task;

static int idle_task_routine(void* args){
	while(1){
		cpu_relax();
	}

	__builtin_unreachable();
}

static struct task* _next(){
	struct task* next_task = 0x0;

	unsigned long flags;
	spin_lock_irqsave(&scheduler_spinlock, &flags);

	if(likely(!list_empty(&_readyQueue))){
		next_task = list_entry(_readyQueue.next, struct task, queue);
		list_remove(&next_task->queue);

		BUG_MSG(next_task->state >= TASK_ZOMBIE, "Impossible state: %d\n", next_task->state);
	}

	spin_unlock_irqrestore(&scheduler_spinlock, &flags);

	return next_task;
}

// Request resched on every tick
static void scheduler_tick(void* unused){
	need_resched = 1;
}

asmlinkage int preempt_should_resched(void){
	struct task *cur = current;

	if (!need_resched)
		return 0;

	if (!regs_is_user_mode(&cur->regs) && cur && cur != &idle_task)
		return 0;

	need_resched = 0;
	return 1;
}

asmlinkage void schedule(){
	if(unlikely(!scheduling)){
		return;
	}

	struct task* next_task = _next();
	struct task* prev_task = current;

	if(unlikely(next_task == NULL)){
		if(prev_task->state >= TASK_ZOMBIE){
			next_task = &idle_task;
		} else{
			next_task = prev_task;
		}
	}

	context_switch(prev_task, next_task);
}

static int __init create_idle_task(){
	memset(&idle_task, 0x0, sizeof(struct task));
	void* ksp = kzalloc(PROC_KERNEL_STACK_SIZE);
	if(!ksp){
		return -ENOMEM;
	}

	memcpy(idle_task.name, "idle task", sizeof(idle_task.name));
	idle_task.kstack = ksp;
	copy_thread(0x0, &idle_task, idle_task_routine, 0x0);
	idle_task.pid = 0;

	return SUCCESS;
}

int __init scheduler_init(){
	int res = clockevent_register_listener(scheduler_tick, 0x0);
	if(res < 0){
		return res;
	}

	return create_idle_task();
}

void __init scheduler_start(){
	scheduling = 1;
}

void scheduler_add(struct task* task){
	BUG_ON(!list_empty(&task->queue));
	BUG_ON(task->state != TASK_READY);

	unsigned long flags;
	spin_lock_irqsave(&scheduler_spinlock, &flags);
	list_add_tail(&task->queue, &_readyQueue);
	spin_unlock_irqrestore(&scheduler_spinlock, &flags);
}

void scheduler_remove(struct task* task){
	unsigned long flags;
	spin_lock_irqsave(&scheduler_spinlock, &flags);
	list_remove(&task->queue);
	spin_unlock_irqrestore(&scheduler_spinlock, &flags);
}
