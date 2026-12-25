// icnt: runs as the only process (rdinit=/icnt) under QEMU -icount shift=0, where one executed instruction takes exactly
// 1 ns of guest time. So every time printed here is a number of instructions, without any cache or memory effect.
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
static long long now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static int cmp(const void *a, const void *b) { long long x = *(const long long *)a, y = *(const long long *)b; return (x > y) - (x < y); }
static void fifo(int prio) { struct sched_param p = {.sched_priority = prio}; if (sched_setscheduler(0, prio ? SCHED_FIFO : SCHED_OTHER, &p)) perror("sched"); }
enum { N = 1000 };
static long long d[N];
static void wake(const char *name, int offset_us) {
    long long next = (now() / 1000000 + 5) * 1000000 + offset_us * 1000LL;
    for (int i = 0; i < N; ++i, next += 1000000) {
        struct timespec t = {next / 1000000000, next % 1000000000}; clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, 0); d[i] = now() - next;
    }
    double s = 0; for (int i = 0; i < N; ++i) s += d[i];
    qsort(d, N, sizeof *d, cmp); printf("%-46s median %6lld  mean %7.0f  p99 %6lld\n", name, d[N / 2], s / N, d[N * 99 / 100]); fflush(stdout);
}
static int a[2], b[2];
static void *echo(void *x) { (void)x; fifo(50); char c; while (read(a[0], &c, 1) == 1) if (write(b[1], &c, 1) != 1) break; return 0; }
int main(void) {
    mount("proc", "/proc", "proc", 0, 0); struct utsname u; uname(&u); printf("ICNT %s %s\n", u.release, u.version);
    fifo(80); usleep(300000);
    pid_t hog = fork(); if (!hog) { fifo(0); for (volatile long i = 0;; ++i) {} }
    wake("wake-up, busy core, 500 us after the tick", 500); wake("wake-up, busy core, together with the tick", 0); kill(hog, SIGKILL); waitpid(hog, 0, 0);
    enum { K = 5000 }; long long t = now(); for (int i = 0; i < K; ++i) syscall(SYS_getppid);
    printf("%-46s %6.0f\n", "system call (getppid)", (double)(now() - t) / K);
    if (pipe(a) || pipe(b)) return 1; pthread_t th; pthread_create(&th, 0, echo, 0); usleep(20000); fifo(50); char c = 0;
    t = now(); for (int i = 0; i < K; ++i) { if (write(a[1], &c, 1) != 1 || read(b[0], &c, 1) != 1) break; }
    printf("%-46s %6.0f\n", "two thread switches through pipes", (double)(now() - t) / K);
    int s = socket(AF_INET, SOCK_DGRAM, 0); struct sockaddr_in me = {.sin_family = AF_INET, .sin_port = htons(9), .sin_addr = {htonl(INADDR_LOOPBACK)}};
    if (system("true")) {} // no shell here; the loopback interface is brought up below
    struct { char n[16]; short f; char pad[22]; } ifr = {.n = "lo", .f = 0x1}; extern int ioctl(int, unsigned long, ...); if (ioctl(s, 0x8914, &ifr)) perror("lo up");
    if (!bind(s, (void *)&me, sizeof me) && !connect(s, (void *)&me, sizeof me)) { char buf[64] = {0}; int ok = 0; t = now(); for (int i = 0; i < K; ++i) ok += send(s, buf, 64, 0) == 64 && recv(s, buf, 64, 0) == 64; printf("%-46s %6.0f  (%d ok)\n", "64-byte UDP message to itself", (double)(now() - t) / K, ok); }
    else perror("udp");
    fflush(stdout); sync(); reboot(RB_POWER_OFF); return 0;
}
