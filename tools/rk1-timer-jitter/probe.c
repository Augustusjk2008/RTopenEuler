// SPDX-License-Identifier: GPL-2.0
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <sched.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>
#include "kernel/jitter_abi.h"

#define NS 1000000000ULL
#define BINS (4096 + 64 * 16)
typedef unsigned long long u64;
typedef long long s64;

struct window {
    u64 samples, late_max, peak_at, skipped, exceeded, jitter_max, intervals, jitter_over;
};
struct raw_sample { u64 deadline, at, ticks; };
struct stats {
    u64 late[BINS], jitter[BINS];
    u64 samples, valid_intervals, late_max, skipped, exceeded;
    s64 jitter_min, jitter_max;
    u64 prev_at, prev_due, prev_ticks, start, period, budget, jitter_budget, jitter_over, raw_limit;
    unsigned int seconds;
    struct window *windows;
    struct raw_sample *raw;
};

static void die(const char *where) { perror(where); exit(1); }
static void invalid(const char *why) { fprintf(stderr, "%s\n", why); exit(2); }
static u64 number(const char *s, u64 lo, u64 hi) {
    char *end;
    errno = 0;
    u64 v = strtoull(s, &end, 10);
    if (*s < '0' || *s > '9' || *end || errno || v < lo || v > hi)
        invalid("argument outside supported range");
    return v;
}
static u64 ns_now(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) die("clock_gettime");
    return (u64)ts.tv_sec * NS + ts.tv_nsec;
}
static struct timespec ts_ns(u64 ns) {
    return (struct timespec){.tv_sec = ns / NS, .tv_nsec = ns % NS};
}
/* Integer microseconds rounded up; 1 us up to 4095, then 16 bins per octave. */
static unsigned bin_for(u64 ns) {
    u64 us = (ns + 999) / 1000;
    if (us < 4096) return (unsigned)us;
    unsigned g = 63U - (unsigned)__builtin_clzll(us) - 12;
    return 4096 + 16 * g + (unsigned)(us >> (g + 8)) - 16;
}
static u64 bin_upper(unsigned i) {
    if (i < 4096) return i;
    unsigned g = (i - 4096) / 16;
    return ((17ULL + (i - 4096) % 16) << (g + 8)) - 1;
}
static void record(struct stats *s, const struct jitter_event *e) {
    u64 now = e->observed_ns, due = e->deadline_ns;
    if (now < due || !e->ticks || (s->samples && now < s->prev_at))
        invalid("inconsistent monotonic timer sample");
    u64 late = now - due, second = (now - s->start) / NS;
    struct window *w = &s->windows[second < s->seconds ? second : s->seconds - 1];
    if (!w->samples || late > w->late_max) {
        w->late_max = late;
        w->peak_at = now - s->start;
    }
    if (s->samples && due == s->prev_due + s->prev_ticks * s->period) {
        s64 delta = (s64)(now - s->prev_at) - (s64)(due - s->prev_due);
        u64 magnitude = llabs(delta);
        if (!s->valid_intervals || delta < s->jitter_min) s->jitter_min = delta;
        if (!s->valid_intervals || delta > s->jitter_max) s->jitter_max = delta;
        if (magnitude > w->jitter_max) w->jitter_max = magnitude;
        if (s->jitter_budget && magnitude > s->jitter_budget) {
            s->jitter_over++;
            w->jitter_over++;
        }
        w->intervals++;
        s->jitter[bin_for(magnitude)]++;
        s->valid_intervals++;
    }
    if (s->samples < s->raw_limit)
        s->raw[s->samples] = (struct raw_sample){due, now, e->ticks};
    s->prev_at = now; s->prev_due = due; s->prev_ticks = e->ticks;
    s->samples++; w->samples++;
    s->skipped += e->ticks - 1; w->skipped += e->ticks - 1;
    if (s->budget && late > s->budget) { s->exceeded++; w->exceeded++; }
    if (late > s->late_max) s->late_max = late;
    s->late[bin_for(late)]++;
}

static void histogram(FILE *f, const u64 *h) {
    bool first = true;
    fputc('[', f);
    for (unsigned i = 0; i < BINS; i++) if (h[i]) {
        fprintf(f, "%s[%llu,%llu]", first ? "" : ",", bin_upper(i), h[i]);
        first = false;
    }
    fputc(']', f);
}
static void results(struct stats *s, int cpu, struct jitter_counts c, u64 ticks) {
    char path[64];
    if (s->raw_limit) {
        snprintf(path, sizeof(path), "cpu-%d-samples.csv", cpu);
        FILE *raw = fopen(path, "wx");
        if (!raw) die(path);
        fputs("deadline_mono_ns,observed_mono_ns,elapsed_periods\n", raw);
        for (u64 i = 0; i < s->samples && i < s->raw_limit; i++)
            fprintf(raw, "%llu,%llu,%llu\n", s->raw[i].deadline, s->raw[i].at, s->raw[i].ticks);
        if (ferror(raw) || fclose(raw)) die("raw CSV");
    }
    snprintf(path, sizeof(path), "cpu-%d.json", cpu);
    FILE *f = fopen(path, "wx");
    if (!f) die(path);
    fprintf(f, "{\"cpu\":%d,\"samples\":%llu,\"intervals\":%llu,\"ticks\":%llu,"
            "\"skipped\":%llu,\"dropped\":%llu,\"wrong_cpu\":%llu,\"over_budget\":%llu,\"jitter_over_budget\":%llu,"
            "\"late_max_ns\":%llu,\"jitter_min_ns\":%lld,\"jitter_max_ns\":%lld,"
            "\"late_hist_us\":", cpu, s->samples, s->valid_intervals, ticks,
            (u64)c.skipped, (u64)c.dropped, (u64)c.wrong_cpu, s->exceeded, s->jitter_over,
            s->late_max, s->jitter_min, s->jitter_max);
    histogram(f, s->late);
    fputs(",\"jitter_hist_us\":", f);
    histogram(f, s->jitter);
    fputs(",\"windows\":[", f);
    for (unsigned i = 0; i < s->seconds; i++) {
        struct window *w = s->windows + i;
        fprintf(f, "%s[%u,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu]", i ? "," : "", i,
                w->samples, w->late_max, w->jitter_max, w->skipped, w->exceeded, w->peak_at,
                w->intervals, w->jitter_over);
    }
    fputs("]}\n", f);
    if (ferror(f) || fclose(f)) die("JSON output");
}

/* The runner waits for READY from all selected CPUs before dispatching a common monotonic epoch. */
int main(int argc, char **argv) {
    if (argc != 10) invalid("probe BACKEND CPU PERIOD_US SECONDS FIFO_PRIORITY MLOCK BUDGET_US JITTER_BUDGET_US RAW_LIMIT");
    bool user = !strcmp(argv[1], "user"), soft = !strcmp(argv[1], "soft");
    if (!user && !soft && strcmp(argv[1], "hard")) invalid("unknown backend");
    int cpu = number(argv[2], 0, CPU_SETSIZE - 1);
    u64 period = number(argv[3], 50, 1000000) * 1000;
    unsigned seconds = number(argv[4], 1, 86400);
    struct sched_param sp = {.sched_priority = number(argv[5], 0, 99)};
    bool lock = number(argv[6], 0, 1);
    struct stats *s = calloc(1, sizeof(*s));
    if (!s) die("stats");
    s->period = period; s->seconds = seconds;
    s->budget = number(argv[7], 0, 86400000000ULL) * 1000;
    s->jitter_budget = number(argv[8], 0, 86400000000ULL) * 1000;
    u64 ticks = (u64)seconds * NS / period;
    s->raw_limit = number(argv[9], 0, 1000000);
    if (s->raw_limit > ticks) s->raw_limit = ticks;
    s->windows = calloc(seconds, sizeof(*s->windows));
    if (s->raw_limit) s->raw = calloc(s->raw_limit, sizeof(*s->raw));
    if (!s->windows || (s->raw_limit && !s->raw)) die("sample buffers");
    cpu_set_t mask;
    CPU_ZERO(&mask); CPU_SET(cpu, &mask);
    if (sched_setaffinity(0, sizeof(mask), &mask)) die("sched_setaffinity");
    if (sched_setscheduler(0, sp.sched_priority ? SCHED_FIFO : SCHED_OTHER, &sp)) die("sched_setscheduler");
    if (lock && mlockall(MCL_CURRENT | MCL_FUTURE)) die("mlockall");
    int fd = user ? timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC) : open("/dev/rk1-hrjitter", O_RDWR | O_CLOEXEC);
    if (fd < 0) die(user ? "timerfd_create" : "/dev/rk1-hrjitter");
    puts("READY"); fflush(stdout);
    if (scanf("%llu", &s->start) != 1 || !s->start) invalid("missing start timestamp");
    u64 first = s->start + period;
    if (ns_now() >= first) invalid("start epoch already passed");
    struct jitter_counts c = {0};
    if (user) {
        struct itimerspec spec = {.it_value = ts_ns(first), .it_interval = ts_ns(period)};
        if (timerfd_settime(fd, TFD_TIMER_ABSTIME, &spec, NULL)) die("timerfd_settime");
        puts("ARMED"); fflush(stdout);
        for (u64 taken = 0; taken < ticks;) {
            uint64_t count;
            ssize_t got = read(fd, &count, sizeof(count));
            u64 now = ns_now();
            if (got < 0 && errno == EINTR) continue;
            if (got != sizeof(count) || !count) die("timerfd read");
            if (sched_getcpu() != cpu) c.wrong_cpu++;
            if (count > ticks - taken) count = ticks - taken;
            struct jitter_event event = {first + taken * period, now, count};
            record(s, &event);
            taken += count;
        }
        c.callbacks = s->samples; c.skipped = s->skipped;
    } else {
        struct jitter_plan plan = {first, period, ticks, (unsigned)cpu, soft};
        if (ioctl(fd, JITTER_START, &plan)) die("start hrtimer");
        puts("ARMED"); fflush(stdout);
        struct jitter_event batch[32];
        for (;;) {
            ssize_t n = read(fd, batch, sizeof(batch));
            if (n < 0 && errno == EAGAIN) {
                struct timespec pause = {.tv_nsec = 5000000};
                nanosleep(&pause, NULL);
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            if (n < 0) die("hrtimer read");
            if (!n) break;
            if ((size_t)n % sizeof(*batch)) invalid("short event record");
            for (size_t i = 0; i < (size_t)n / sizeof(*batch); i++) record(s, batch + i);
        }
        if (ioctl(fd, JITTER_COUNTS, &c)) die("read hrtimer counts");
    }
    close(fd);
    if (c.callbacks + c.skipped != ticks || c.callbacks != s->samples + c.dropped)
        invalid("timer accounting mismatch");
    if (lock) munlockall();
    sp.sched_priority = 0;
    if (sched_setscheduler(0, SCHED_OTHER, &sp)) die("reset reader scheduler");
    results(s, cpu, c, ticks);
    return 0;
}
