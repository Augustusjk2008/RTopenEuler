/* SPDX-License-Identifier: GPL-2.0 */
/* Interface between rk1_rtbench.ko and the rk1-rtbench runner. */
#ifndef RK1_RTBENCH_ABI_H
#define RK1_RTBENCH_ABI_H
#include <linux/types.h>
#include <linux/ioctl.h>

#define RTB_ABI_VERSION 1
#define RTB_MAX_CPUS 32
#define RTB_MAX_STATES 6
#define RTB_STATE_BUSY (-1)    /* the CPU was not idle at the deadline */
#define RTB_STATE_UNKNOWN (-2) /* idle tracking unavailable */

/* Start one CPU-pinned periodic hrtimer; issue from a thread bound to that CPU only. */
struct rtb_plan {
	__u64 first_ns, period_ns, ticks;
	__u32 cpu, soft;
};

/*
 * One timer callback. idle_state is the cpuidle state the CPU left to serve this
 * deadline; idle_enter_ns/idle_exit_ns bound that idle period (CLOCK_MONOTONIC).
 */
struct rtb_event {
	__u64 deadline_ns, observed_ns, ticks;
	__u64 idle_enter_ns, idle_exit_ns;
	__s32 idle_state;
	__u32 reserved;
};

struct rtb_counts {
	__u64 callbacks, skipped, dropped, wrong_cpu;
};

struct rtb_info {
	__u32 abi, nr_cpus, idle_tracking, record_bytes;
	__u64 map_bytes;
};

/*
 * Per-CPU idle record in a read-only page (mmap offset 0). Only the owning CPU
 * writes it; seq is odd while an update is in progress.
 */
struct rtb_idle {
	__u32 seq;
	__s32 state;              /* last state entered, -1 before the first entry */
	__u64 enter_ns, exit_ns;  /* exit_ns < enter_ns while the CPU is idle */
	__u64 entries[RTB_MAX_STATES];
	__u64 reserved[7];
};

#define RTB_START  _IOW('R', 1, struct rtb_plan)
#define RTB_COUNTS _IOR('R', 2, struct rtb_counts)
#define RTB_INFO   _IOR('R', 3, struct rtb_info)
#endif
