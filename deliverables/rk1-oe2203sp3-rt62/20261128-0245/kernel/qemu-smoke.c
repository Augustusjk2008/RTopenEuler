// SPDX-License-Identifier: MIT
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

static int set_cpu_online(const char *state)
{
    const char *path = "/sys/devices/system/cpu/cpu1/online";
    int fd = open(path, O_WRONLY);
    if (fd < 0)
        return 1;
    ssize_t wrote = write(fd, state, 1);
    close(fd);
    if (wrote != 1)
        return 1;

    fd = open(path, O_RDONLY);
    if (fd < 0)
        return 1;
    char result;
    ssize_t got = read(fd, &result, 1);
    close(fd);
    return got != 1 || result != state[0];
}

static int check(void)
{
    struct utsname uts;
    struct sched_param param = { .sched_priority = 1 };
    struct timespec deadline;
    char rt[8] = {0};
    int fd;

    if (mount("sysfs", "/sys", "sysfs", 0, 0) < 0 || uname(&uts) < 0)
        return 1;
    fd = open("/sys/kernel/realtime", O_RDONLY);
    if (fd < 0 || read(fd, rt, sizeof(rt) - 1) < 1)
        return 1;
    close(fd);
    printf("uname=%s machine=%s realtime=%s", uts.release, uts.machine, rt);
    if (strcmp(uts.release, "5.10.0-rk1-rt62") ||
        strcmp(uts.machine, "aarch64") || strcmp(rt, "1\n"))
        return 1;
    if (sched_setscheduler(0, SCHED_FIFO, &param) < 0 ||
        sched_getscheduler(0) != SCHED_FIFO ||
        clock_gettime(CLOCK_MONOTONIC, &deadline) < 0)
        return 1;
    deadline.tv_sec++;
    if (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &deadline, 0))
        return 1;
    puts("SCHED_FIFO and absolute CLOCK_MONOTONIC timer OK");
    cpu_set_t mask;
    CPU_ZERO(&mask);
    CPU_SET(0, &mask);
    if (sched_setaffinity(0, sizeof(mask), &mask) < 0 ||
        set_cpu_online("0") || set_cpu_online("1"))
        return 1;
    CPU_ZERO(&mask);
    CPU_SET(1, &mask);
    if (sched_setaffinity(0, sizeof(mask), &mask) < 0 || sched_getcpu() != 1)
        return 1;
    puts("CPU1 offline/online and user affinity migration OK");
    return 0;
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    puts(check() == 0 ? "RK1-QEMU-RT-PASS" : "RK1-QEMU-RT-FAIL");
    reboot(RB_POWER_OFF);
    for (;;)
        pause();
}
