// icnt8: the only process (rdinit=/icnt) under QEMU -icount shift=0 with 8 CPUs. For each CPU: instructions from the timer
// of a SCHED_FIFO thread to the thread, on a busy core, for wake-ups at whole milliseconds (where RTBench and every loop
// that rounds its start to a millisecond wake up), and where in the millisecond the wake-ups are expensive on that CPU.
#define _GNU_SOURCE
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
static long long now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static int cmp(const void *a, const void *b) { long long x = *(const long long *)a, y = *(const long long *)b; return (x > y) - (x < y); }
static void set(int cpu, int prio) { cpu_set_t s; CPU_ZERO(&s); CPU_SET(cpu, &s); struct sched_param p = {.sched_priority = prio}; if (sched_setaffinity(0, sizeof s, &s) || sched_setscheduler(0, prio ? SCHED_FIFO : SCHED_OTHER, &p)) perror("sched"); }
enum { N = 151, M = 15 };
static long long wake(int n, long long offset_ns) {
    static long long d[N]; long long next = (now() / 1000000 + 3) * 1000000 + offset_ns;
    for (int i = 0; i < n; ++i, next += 1000000) { struct timespec t = {next / 1000000000, next % 1000000000}; clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, 0); d[i] = now() - next; }
    qsort(d, n, sizeof *d, cmp); return d[n / 2];
}
int main(void) {
    mount("proc", "/proc", "proc", 0, 0); struct utsname u; uname(&u); printf("ICNT %s %s\n", u.release, u.version); fflush(stdout);
    usleep(500000);
    for (int cpu = 0; cpu < 8; ++cpu) {
        set(cpu, 80); pid_t hog = fork(); if (!hog) { set(cpu, 0); for (volatile long i = 0;; ++i) {} }
        wake(5, 0); const long long whole = wake(N, 0); int at = -1; long long most = 0;
        for (int k = 0; k < 16; ++k) { const long long v = wake(M, k * 62500LL); if (v > most) { most = v; at = k; } }
        printf("CPU %d: whole millisecond %6lld instructions; most expensive at +%6.1f us (%lld)\n", cpu, whole, at * 62.5, most); fflush(stdout);
        kill(hog, SIGKILL); waitpid(hog, 0, 0);
    }
    printf("END\n"); fflush(stdout); sync(); reboot(RB_POWER_OFF); return 0;
}
