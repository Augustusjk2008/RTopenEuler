// SPDX-License-Identifier: GPL-2.0
/* Per-open, CPU-pinned hrtimer. The callback never allocates, prints or wakes a reader. */
#include <linux/fs.h>
#include <linux/hrtimer.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include "jitter_abi.h"

#define RING_SIZE 4096
struct session {
	struct hrtimer timer;
	struct mutex setup;
	raw_spinlock_t lock;
	struct jitter_counts counts;
	struct jitter_event ring[RING_SIZE];
	u64 period, remaining;
	unsigned int head, tail, used, cpu;
	bool started, done;
};

static enum hrtimer_restart sample(struct hrtimer *timer)
{
	u64 now = ktime_get_ns();
	struct session *s = container_of(timer, struct session, timer);
	u64 due = ktime_to_ns(hrtimer_get_expires(timer));
	u64 elapsed = hrtimer_forward(timer, ns_to_ktime(now), ns_to_ktime(s->period));
	unsigned long flags;
	bool finished;

	elapsed = min(s->remaining, max_t(u64, 1, elapsed));
	s->remaining -= elapsed;
	finished = !s->remaining;
	raw_spin_lock_irqsave(&s->lock, flags);
	s->counts.callbacks++;
	if (raw_smp_processor_id() != s->cpu)
		s->counts.wrong_cpu++;
	s->counts.skipped += elapsed - 1;
	if (s->used < RING_SIZE) {
		s->ring[s->head] = (struct jitter_event){due, now, elapsed};
		s->head = (s->head + 1) % RING_SIZE;
		s->used++;
	} else {
		s->counts.dropped++;
	}
	s->done = finished;
	raw_spin_unlock_irqrestore(&s->lock, flags);
	return finished ? HRTIMER_NORESTART : HRTIMER_RESTART;
}

static int jitter_open(struct inode *ino, struct file *file)
{
	struct session *s = kvzalloc(sizeof(*s), GFP_KERNEL);
	if (!s)
		return -ENOMEM;
	mutex_init(&s->setup);
	raw_spin_lock_init(&s->lock);
	file->private_data = s;
	return nonseekable_open(ino, file);
}

static long jitter_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct session *s = file->private_data;
	void __user *ptr = (void __user *)arg;
	struct jitter_plan p;
	struct jitter_counts counts;
	enum hrtimer_mode mode;
	unsigned long flags;
	int err = 0;

	if (cmd == JITTER_COUNTS) {
		raw_spin_lock_irqsave(&s->lock, flags);
		counts = s->counts;
		raw_spin_unlock_irqrestore(&s->lock, flags);
		return copy_to_user(ptr, &counts, sizeof(counts)) ? -EFAULT : 0;
	}
	if (cmd != JITTER_START)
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

static ssize_t jitter_read(struct file *file, char __user *buf, size_t len, loff_t *off)
{
	struct session *s = file->private_data;
	struct jitter_event batch[32];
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

static int jitter_release(struct inode *ino, struct file *file)
{
	struct session *s = file->private_data;
	if (s->started)
		hrtimer_cancel(&s->timer);
	kvfree(s);
	return 0;
}

static const struct file_operations jitter_ops = {
	.owner = THIS_MODULE, .open = jitter_open, .read = jitter_read,
	.unlocked_ioctl = jitter_ioctl, .release = jitter_release, .llseek = no_llseek,
};
static struct miscdevice jitter_dev = {
	.minor = MISC_DYNAMIC_MINOR, .name = "rk1-hrjitter", .fops = &jitter_ops, .mode = 0600,
};
module_misc_device(jitter_dev);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RK1 pinned hard/soft hrtimer callback timestamp sampler");
