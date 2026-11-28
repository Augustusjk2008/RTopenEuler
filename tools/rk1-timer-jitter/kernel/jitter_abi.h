// SPDX-License-Identifier: GPL-2.0
#ifndef RK1_JITTER_ABI_H
#define RK1_JITTER_ABI_H
#include <linux/types.h>
#include <linux/ioctl.h>

struct jitter_plan {
	__u64 first_ns, period_ns, ticks;
	__u32 cpu, soft;
};

struct jitter_event {
	__u64 deadline_ns, observed_ns, ticks;
};

struct jitter_counts {
	__u64 callbacks, skipped, dropped, wrong_cpu;
};

#define JITTER_START _IOW('J', 1, struct jitter_plan)
#define JITTER_COUNTS _IOR('J', 2, struct jitter_counts)
#endif
