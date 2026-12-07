// SPDX-License-Identifier: GPL-2.0
/*
 * rk1_rtbench: CPU-pinned hard/soft hrtimer samplers plus per-CPU idle tracking.
 *
 * Each open file owns one periodic hrtimer. The callback stamps the time, tags
 * the sample with the idle state the CPU left for this deadline and queues it in
 * a ring; it never allocates, prints or wakes anyone. A cpu_idle tracepoint
 * probe keeps, per CPU, the last idle state entered and when it was entered and
 * left, in one page that user space maps read-only. The runner uses the same
 * page to tag its own real-time thread samples.
 */
#include <linux/fs.h>
#include <linux/hrtimer.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/timekeeping.h>
#include <linux/uaccess.h>
#include <trace/events/power.h>
#include "../rtbench_abi.h"

#define RING_SIZE 8192

static struct rtb_idle *idle_page;
static bool idle_tracking;

struct session {
	struct hrtimer timer;
	struct mutex setup;
	raw_spinlock_t lock;
	struct rtb_counts counts;
	u64 period, remaining;
	unsigned int head, tail, used, cpu;
	bool started, done;
	struct rtb_event ring[RING_SIZE];
};

/* Runs on the CPU it describes, with interrupts off: no concurrent writer. */
static void rtb_idle_probe(void *data, unsigned int state, unsigned int cpu)
{
	struct rtb_idle *r;
	u64 now;

	if (cpu >= RTB_MAX_CPUS)
		return;
	r = &idle_page[cpu];
	now = ktime_get_mono_fast_ns();
	WRITE_ONCE(r->seq, r->seq + 1);
	smp_wmb();
	if (state == (unsigned int)PWR_EVENT_EXIT) {
		WRITE_ONCE(r->exit_ns, now);
	} else {
		WRITE_ONCE(r->state, (s32)state);
		WRITE_ONCE(r->enter_ns, now);
		if (state < RTB_MAX_STATES)
			WRITE_ONCE(r->entries[state], r->entries[state] + 1);
	}
	smp_wmb();
	WRITE_ONCE(r->seq, r->seq + 1);
}

/*
 * Called on the sampled CPU. The idle task cannot run while this context is
 * runnable, so the record is stable. A deadline inside the last idle period
 * means the CPU had to leave that state to serve it.
 */
static void tag(struct rtb_event *e, unsigned int cpu)
{
	const struct rtb_idle *r;

	e->idle_enter_ns = e->idle_exit_ns = 0;
	if (!idle_tracking || cpu >= RTB_MAX_CPUS) {
		e->idle_state = RTB_STATE_UNKNOWN;
		return;
	}
	r = &idle_page[cpu];
	e->idle_enter_ns = READ_ONCE(r->enter_ns);
	e->idle_exit_ns = READ_ONCE(r->exit_ns);
	if (e->idle_exit_ns >= e->idle_enter_ns && e->idle_enter_ns && e->idle_enter_ns <= e->deadline_ns &&
	    e->idle_exit_ns >= e->deadline_ns)
		e->idle_state = READ_ONCE(r->state);
	else
		e->idle_state = RTB_STATE_BUSY;
}

static enum hrtimer_restart sample(struct hrtimer *timer)
{
	u64 now = ktime_get_ns();
	struct session *s = container_of(timer, struct session, timer);
	u64 due = ktime_to_ns(hrtimer_get_expires(timer));
	u64 elapsed = hrtimer_forward(timer, ns_to_ktime(now), ns_to_ktime(s->period));
	unsigned int cpu = raw_smp_processor_id();
	struct rtb_event e = { .deadline_ns = due, .observed_ns = now };
	unsigned long flags;
	bool finished;

	elapsed = min(s->remaining, max_t(u64, 1, elapsed));
	s->remaining -= elapsed;
	finished = !s->remaining;
	e.ticks = elapsed;
	tag(&e, cpu);
	raw_spin_lock_irqsave(&s->lock, flags);
	s->counts.callbacks++;
	if (cpu != s->cpu)
		s->counts.wrong_cpu++;
	s->counts.skipped += elapsed - 1;
	if (s->used < RING_SIZE) {
		s->ring[s->head] = e;
		s->head = (s->head + 1) % RING_SIZE;
		s->used++;
	} else {
		s->counts.dropped++;
	}
	s->done = finished;
	raw_spin_unlock_irqrestore(&s->lock, flags);
	return finished ? HRTIMER_NORESTART : HRTIMER_RESTART;
}

static int rtb_open(struct inode *ino, struct file *file)
{
	struct session *s = kvzalloc(sizeof(*s), GFP_KERNEL);

	if (!s)
		return -ENOMEM;
	mutex_init(&s->setup);
	raw_spin_lock_init(&s->lock);
	file->private_data = s;
	return nonseekable_open(ino, file);
}

static long rtb_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct session *s = file->private_data;
	void __user *ptr = (void __user *)arg;
	struct rtb_plan p;
	struct rtb_counts counts;
	struct rtb_info info;
	enum hrtimer_mode mode;
	unsigned long flags;
	int err = 0;

	if (cmd == RTB_INFO) {
		info = (struct rtb_info){ .abi = RTB_ABI_VERSION, .nr_cpus = nr_cpu_ids,
					  .idle_tracking = idle_tracking,
					  .record_bytes = sizeof(struct rtb_idle), .map_bytes = PAGE_SIZE };
		return copy_to_user(ptr, &info, sizeof(info)) ? -EFAULT : 0;
	}
	if (cmd == RTB_COUNTS) {
		raw_spin_lock_irqsave(&s->lock, flags);
		counts = s->counts;
		raw_spin_unlock_irqrestore(&s->lock, flags);
		return copy_to_user(ptr, &counts, sizeof(counts)) ? -EFAULT : 0;
	}
	if (cmd != RTB_START)
		return -ENOTTY;
	if (copy_from_user(&p, ptr, sizeof(p)))
		return -EFAULT;
	if (p.period_ns < 50000 || p.period_ns > NSEC_PER_SEC || p.soft > 1 ||
	    !p.ticks || p.ticks > (86400ULL * NSEC_PER_SEC) / p.period_ns ||
	    p.first_ns > KTIME_MAX - p.ticks * p.period_ns)
		return -EINVAL;
	mutex_lock(&s->setup);
	if (s->started) {
		err = -EBUSY;
		goto out;
	}
	mode = p.soft ? HRTIMER_MODE_ABS_PINNED_SOFT : HRTIMER_MODE_ABS_PINNED_HARD;
	hrtimer_init(&s->timer, CLOCK_MONOTONIC, mode);
	s->timer.function = sample;
	s->period = p.period_ns;
	s->remaining = p.ticks;
	s->cpu = p.cpu;
	migrate_disable();
	if (p.cpu != smp_processor_id() || cpumask_weight(current->cpus_ptr) != 1)
		err = -EINVAL;
	else if (p.first_ns <= ktime_get_ns())
		err = -ETIME;
	else {
		s->started = true;
		hrtimer_start(&s->timer, ns_to_ktime(p.first_ns), mode);
	}
	migrate_enable();
out:
	mutex_unlock(&s->setup);
	return err;
}

static ssize_t rtb_read(struct file *file, char __user *buf, size_t len, loff_t *off)
{
	struct session *s = file->private_data;
	struct rtb_event batch[32];
	unsigned int i, n = min_t(size_t, ARRAY_SIZE(batch), len / sizeof(batch[0]));
	unsigned long flags;
	bool done;

	if (!n)
		return -EINVAL;
	raw_spin_lock_irqsave(&s->lock, flags);
	done = s->done;
	n = min(n, s->used);
	for (i = 0; i < n; i++) {
		batch[i] = s->ring[s->tail];
		s->tail = (s->tail + 1) % RING_SIZE;
	}
	s->used -= n;
	raw_spin_unlock_irqrestore(&s->lock, flags);
	if (!n)
		return done ? 0 : -EAGAIN;
	len = n * sizeof(batch[0]);
	return copy_to_user(buf, batch, len) ? -EFAULT : (ssize_t)len;
}

static int rtb_mmap(struct file *file, struct vm_area_struct *vma)
{
	if (vma->vm_pgoff || vma->vm_end - vma->vm_start != PAGE_SIZE || (vma->vm_flags & VM_WRITE))
		return -EINVAL;
	vma->vm_flags &= ~VM_MAYWRITE;
	vma->vm_flags |= VM_DONTEXPAND | VM_DONTDUMP;
	return vm_insert_page(vma, vma->vm_start, virt_to_page(idle_page));
}

static int rtb_release(struct inode *ino, struct file *file)
{
	struct session *s = file->private_data;

	if (s->started)
		hrtimer_cancel(&s->timer);
	kvfree(s);
	return 0;
}

static const struct file_operations rtb_ops = {
	.owner = THIS_MODULE, .open = rtb_open, .read = rtb_read, .mmap = rtb_mmap,
	.unlocked_ioctl = rtb_ioctl, .release = rtb_release, .llseek = no_llseek,
};
static struct miscdevice rtb_dev = {
	.minor = MISC_DYNAMIC_MINOR, .name = "rk1-rtbench", .fops = &rtb_ops, .mode = 0600,
};

static int __init rtb_init(void)
{
	int cpu, err;

	BUILD_BUG_ON(sizeof(struct rtb_idle) * RTB_MAX_CPUS > PAGE_SIZE);
	idle_page = (struct rtb_idle *)get_zeroed_page(GFP_KERNEL);
	if (!idle_page)
		return -ENOMEM;
	for (cpu = 0; cpu < RTB_MAX_CPUS; cpu++)
		idle_page[cpu].state = -1;
	err = register_trace_cpu_idle(rtb_idle_probe, NULL);
	if (err)
		pr_warn("rk1_rtbench: cpu_idle tracepoint unavailable (%d); samples are not tagged\n", err);
	idle_tracking = !err;
	err = misc_register(&rtb_dev);
	if (err) {
		if (idle_tracking) {
			unregister_trace_cpu_idle(rtb_idle_probe, NULL);
			tracepoint_synchronize_unregister();
		}
		free_page((unsigned long)idle_page);
	}
	return err;
}

static void __exit rtb_exit(void)
{
	misc_deregister(&rtb_dev);
	if (idle_tracking) {
		unregister_trace_cpu_idle(rtb_idle_probe, NULL);
		tracepoint_synchronize_unregister();
	}
	free_page((unsigned long)idle_page);
}

module_init(rtb_init);
module_exit(rtb_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RK1 real-time bench: pinned hard/soft hrtimer sampler with idle-state tagging");
