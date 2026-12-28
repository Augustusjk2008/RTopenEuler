// pubtime low SECONDS [PAUSE_US] | pubtime hog SECONDS [BUSY_MS PERIOD_MS] | pubtime high N LABEL: how long publish() takes in a SCHED_FIFO 80 thread (CPU 0) while a normal
// process (CPU 1) publishes to the same topic.
#include "MB_DDF/DDS/DDSCore.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sched.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <vector>
static long long now() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static void pin(int cpu) { cpu_set_t s; CPU_ZERO(&s); CPU_SET(cpu, &s); sched_setaffinity(0, sizeof s, &s); }
int main(int argc, char** v) {
    alarm(120); const bool low = !strcmp(v[1], "low");
    auto& dds = MB_DDF::DDS::DDSCore::instance(); if (!dds.initialize()) return 1;
    auto pub = dds.create_publisher("test://shared"); if (!pub) return 1;
    static char buf[4096];
    if (!strcmp(v[1], "hog")) {   // another real-time activity on the low publisher's core: SCHED_FIFO 50, 5 ms of every 20 ms, or v[3] ms of every v[4] ms
        const long long busy = argc > 4 ? atoll(v[3]) : 5, period = argc > 4 ? atoll(v[4]) : 20;
        pin(1); sched_param q{}; q.sched_priority = 50; sched_setscheduler(0, SCHED_FIFO, &q);
        for (const long long end = now() + atoll(v[2]) * 1000000000LL; now() < end;) { const long long t = now(); while (now() - t < busy * 1000000) {} usleep((period - busy) * 1000); } return 0; }
    if (low) { pin(1); long n = 0; const unsigned pause = argc > 3 ? atoi(v[3]) : 20; for (const long long end = now() + atoll(v[2]) * 1000000000LL; now() < end; ++n) { pub->publish(buf, sizeof buf); if (pause) usleep(pause); } printf("low publisher sent %ld\n", n); return 0; }
    mlockall(MCL_CURRENT | MCL_FUTURE); pin(0); sched_param p{}; p.sched_priority = 80; if (sched_setscheduler(0, SCHED_FIFO, &p)) return 1;
    const int n = atoi(v[2]); std::vector<long long> d(n); timespec next; clock_gettime(CLOCK_MONOTONIC, &next);
    for (int i = 0; i < n; ++i) {
        next.tv_nsec += 2000000; if (next.tv_nsec >= 1000000000) { next.tv_nsec -= 1000000000; ++next.tv_sec; }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);
        const long long t = now(); pub->publish(buf, 64); d[i] = now() - t;
    }
    const long over = std::count_if(d.begin(), d.end(), [](long long x) { return x > 1000000; }); std::sort(d.begin(), d.end());
    printf("%-34s p50 %7.0f  p99 %7.0f  p99.9 %7.0f  max %7.0f us  longer than 1 ms: %ld of %d\n", v[3], d[n / 2] / 1e3, d[n * 99 / 100] / 1e3, d[n * 999L / 1000] / 1e3, d[n - 1] / 1e3, over, n);
}
