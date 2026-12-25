// contend SECONDS [RATE]: how many messages per second several processes can publish to one topic without pause (ordinary priority),
// the processor time each message costs, and the longest publish(). RATE > 0: every process publishes RATE times per second instead.
// Start it with LD_LIBRARY_PATH pointing at the library to measure.
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Debug/Logger.h"
#include "MB_DDF/Tools/Version.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <sched.h>
#include <string>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <csignal>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <vector>
using namespace MB_DDF;
static int64_t now_ns() { timespec t{}; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
struct Shared { std::atomic<int> ready; std::atomic<bool> go, stop; struct { std::atomic<uint64_t> n; std::atomic<int64_t> worst, cpu; } p[8]; };
static int64_t cpu_ns() { timespec t{}; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const int rate = argc > 2 ? std::atoi(argv[2]) : 0;
    const std::string name = "/MB_DDF_CONTEND_" + std::to_string(getpid()), ini = "/tmp" + name + ".ini";
    setenv("MB_DDF_SHM_NAME", name.c_str(), 1);
    { std::FILE* f = std::fopen(ini.c_str(), "w"); std::fputs("[dds]\nshared_memory_mib = 32\ndefault_topic_ring_kib = 1024\n", f); std::fclose(f); }
    LOG_SET_LEVEL_ERROR();
    auto& core = DDS::DDSCore::instance();
    if (!core.initialize_from_file(ini)) return 3;
    auto keep = core.create_writer("contend://x");
    std::vector<int> cpus; cpu_set_t all; sched_getaffinity(0, sizeof all, &all); for (int c = CPU_SETSIZE - 1; c >= 0; --c) if (CPU_ISSET(c, &all)) cpus.push_back(c);
    for (int procs : {1, 2, 4}) for (size_t size : {size_t(64), size_t(1024)}) {
        if (procs > int(cpus.size())) continue;
        auto* sh = static_cast<Shared*>(mmap(nullptr, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0));
        std::vector<pid_t> kids;
        for (int i = 0; i < procs; ++i) { const pid_t k = fork(); if (k == 0) {
            prctl(PR_SET_PDEATHSIG, SIGKILL);
            cpu_set_t s; CPU_ZERO(&s); CPU_SET(cpus[size_t(i)], &s); sched_setaffinity(0, sizeof s, &s);
            auto w = core.create_writer("contend://x"); static char b[4096]; ++sh->ready; while (!sh->go) {}
            uint64_t n = 0; int64_t worst = 0; const int64_t c = cpu_ns(); int64_t next = now_ns() + i * 1000;
            for (int64_t t = now_ns(); !sh->stop; ++n) {
                if (rate > 0) { next += 1000000000LL / rate; const timespec a{next / 1000000000, next % 1000000000}; clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &a, nullptr); t = now_ns(); }
                if (!w->publish(b, size)) _exit(1);
                const int64_t e = now_ns(); if (e - t > worst) worst = e - t; t = e; }
            sh->p[i].cpu = cpu_ns() - c; sh->p[i].n = n; sh->p[i].worst = worst; _exit(0); } kids.push_back(k); }
        while (sh->ready < procs) usleep(1000);
        const int64_t t = now_ns(); sh->go = true; usleep(useconds_t(atof(argv[1]) * 1e6)); sh->stop = true; const double s = double(now_ns() - t) / 1e9;
        int bad = 0; for (pid_t k : kids) { int st; waitpid(k, &st, 0); bad += st != 0; }
        uint64_t n = 0; int64_t worst = 0, cpu = 0; for (int i = 0; i < procs; ++i) { n += sh->p[i].n; cpu += sh->p[i].cpu; if (sh->p[i].worst > worst) worst = sh->p[i].worst; }
        std::printf("%-6s %d publishers, %4zu B: %9.0f messages/s, %6.2f us of processor time each, longest publish %7.2f ms%s\n", std::string(get_version()).c_str(), procs, size, double(n) / s, double(cpu) / double(n ? n : 1) / 1e3, double(worst) / 1e6, bad ? "  A PUBLISHER FAILED" : "");
        std::fflush(stdout); munmap(sh, sizeof(Shared));
    }
    keep.reset(); core.shutdown();
    unlink(ini.c_str()); shm_unlink(name.c_str()); unlink(("/dev/shm/sem." + name.substr(1) + "_sem").c_str()); unlink(("/tmp/_" + name.substr(1) + ".init.lock").c_str());
}
