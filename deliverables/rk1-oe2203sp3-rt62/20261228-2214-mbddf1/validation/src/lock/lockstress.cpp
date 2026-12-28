// lockstress: the write lock of one topic under contention.
//
//   lockstress run SECONDS LIBDIR_A LIBDIR_B [SLOW]
//
// Processes of different priorities (ordinary, and SCHED_FIFO 10-40 when permitted) publish to one topic without pause, with
// publish() and with begin_message()/commit()/cancel(). Six of them are killed at random moments and started again. Three
// survivors with a fixed job and one reader must never notice: every publish() returns, every message arrives complete and in
// order, and afterwards no survivor is left with a priority it inherited. Even processes load libMB_DDF.so.1 from
// LIBDIR_A, odd ones from LIBDIR_B: two versions can be mixed. SLOW multiplies the time limits (emulated machines).
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Debug/Logger.h"
#include "MB_DDF/Tools/Version.h"
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <random>
#include <sched.h>
#include <string>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <vector>
using namespace MB_DDF;
static const char* kTopic = "stress://lock";
static int64_t now_ns() { timespec t{}; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static void sleep_us(long us) { timespec t{us / 1000000, (us % 1000000) * 1000}; nanosleep(&t, nullptr); }
struct Slot { std::atomic<int64_t> beat, worst; std::atomic<uint64_t> count, bad; std::atomic<int> state, prio_after; };
struct Shared { std::atomic<bool> stop; Slot slot[4]; };   // 0-2: surviving publishers, 3: reader
static Shared* sh;
static void map_shared(int fd) { sh = static_cast<Shared*>(mmap(nullptr, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)); }

static void fill(uint8_t* p, uint32_t n, uint32_t id) {
    std::memcpy(p, &id, 4); std::memcpy(p + 4, &n, 4);
    uint32_t x = id * 2654435761u;
    for (uint32_t i = 8; i < n; ++i) { x = x * 1664525u + 1013904223u; p[i] = uint8_t(x >> 24); }
}
static bool good(const uint8_t* p, uint32_t n) {
    uint32_t id, size; std::memcpy(&id, p, 4); std::memcpy(&size, p + 4, 4);
    if (size != n) return false;
    uint32_t x = id * 2654435761u;
    for (uint32_t i = 8; i < n; ++i) { x = x * 1664525u + 1013904223u; if (p[i] != uint8_t(x >> 24)) return false; }
    return true;
}
// Field 18 of /proc/self/stat: 20 for an ordinary thread, -1 - priority for a real-time one, whatever it inherited included.
static int effective_priority() {
    char b[1024]; const int fd = open("/proc/self/stat", O_RDONLY); const ssize_t n = read(fd, b, sizeof b - 1); close(fd);
    b[n > 0 ? n : 0] = 0; char* p = std::strrchr(b, ')'); int f = 2, v = -999;
    for (p = std::strtok(p + 1, " "); p != nullptr; p = std::strtok(nullptr, " ")) if (++f == 18) { v = std::atoi(p); break; }
    return v;
}
static bool set_fifo(int prio) { sched_param q{}; q.sched_priority = prio; return prio <= 0 || sched_setscheduler(0, SCHED_FIFO, &q) == 0; }
static void one(const std::shared_ptr<DDS::Publisher>& w, std::mt19937& rng, uint32_t id, uint8_t* b) {
    const uint32_t n = 8 + rng() % 2000;
    if (rng() % 3 != 0) { fill(b, n, id); if (!w->publish(b, n)) _exit(20); return; }
    auto m = w->begin_message(n);
    if (!m.valid()) _exit(21);
    fill(static_cast<uint8_t*>(m.data()), n, id);
    if (rng() % 4 == 0) m.cancel(); else if (!m.commit(n)) _exit(22);
}

static int publisher(int index, int prio, unsigned seed) {   // index < 0: runs until it is killed
    auto w = DDS::DDSCore::instance().create_writer(kTopic);
    if (!w) return 4;
    LOG_SET_LEVEL_OFF();
    const int prio_before = effective_priority();
    if (!set_fifo(prio)) return 5;
    std::mt19937 rng(seed);
    static uint8_t b[4096];
    const int64_t t_end = now_ns() + 200000000LL;  // never keep a CPU for long at a real-time priority
    int64_t pause_at = t_end;
    if (index < 0) for (uint32_t i = 0;; ++i) { one(w, rng, seed + i, b); if (prio > 0 && now_ns() > pause_at) { sleep_us(2000); pause_at = now_ns() + 20000000LL; } }
    Slot& s = sh->slot[index];
    s.state = 1;
    for (uint32_t i = 0; !sh->stop; ++i) {
        const int64_t t = now_ns();
        one(w, rng, seed + i, b);
        const int64_t took = now_ns() - t;
        if (took > s.worst) s.worst = took;
        s.beat = now_ns(); ++s.count;
        sleep_us(prio > 0 ? 500 : 50);
    }
    if (prio > 0) { sched_param q{}; sched_setscheduler(0, SCHED_OTHER, &q); }
    s.prio_after = effective_priority() == prio_before ? 1 : -1;
    s.state = 2;
    return 0;
}

static int reader() {
    auto r = DDS::DDSCore::instance().create_reader_after_current_sequence(kTopic);
    if (!r) return 4;
    Slot& s = sh->slot[3];
    static uint8_t b[8192];
    s.state = 1;
    while (!sh->stop) {
        const int32_t n = r->read_blocking(b, sizeof b, 1000000, false);
        if (n <= 0) continue;
        if (n < 8 || !good(b, uint32_t(n))) ++s.bad;
        ++s.count; s.beat = now_ns();
    }
    s.worst = int64_t(r->skipped_messages());
    s.state = 2;
    return 0;
}

int main(int argc, char** argv) {
    if (argc >= 6 && std::string(argv[1]) == "child") {  // child FD ROLE PRIO SEED
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        map_shared(std::atoi(argv[2]));
        LOG_SET_LEVEL_ERROR();
        if (!DDS::DDSCore::instance().initialize_from_file(std::getenv("LOCKSTRESS_INI"))) return 3;
        const std::string role = argv[3];
        if (role == "reader") return reader();
        return publisher(role == "victim" ? -1 : std::atoi(role.c_str()), std::atoi(argv[4]), unsigned(std::atoi(argv[5])));
    }
    if (argc < 5) { std::fprintf(stderr, "usage: lockstress run SECONDS LIBDIR_A LIBDIR_B [SLOW]\n"); return 2; }
    const int seconds = std::atoi(argv[2]); const int slow = argc > 5 ? std::atoi(argv[5]) : 1;
    char shm_name[64]; std::snprintf(shm_name, sizeof shm_name, "/MB_DDF_SELFTEST_L%d", getpid());
    char ini[] = "/tmp/lockstress-XXXXXX"; { const int fd = mkstemp(ini); const char t[] = "[dds]\nshared_memory_mib = 32\ndefault_topic_ring_kib = 1024\n"; if (write(fd, t, sizeof t - 1) < 0) return 2; close(fd); }
    const int fd = memfd_create("lockstress", 0); if (ftruncate(fd, sizeof(Shared)) != 0) return 2; map_shared(fd);
    cpu_set_t all; sched_getaffinity(0, sizeof all, &all); std::vector<int> cpus; for (int c = CPU_SETSIZE - 1; c >= 0; --c) if (CPU_ISSET(c, &all)) cpus.push_back(c);
    cpus.resize(std::min<size_t>(cpus.size(), 3));       // eleven processes on three CPUs
    sched_param q{}; q.sched_priority = 1; const bool rt = sched_setscheduler(0, SCHED_FIFO, &q) == 0; q.sched_priority = 0; sched_setscheduler(0, SCHED_OTHER, &q);
    unsigned number = 0;
    auto spawn = [&](const std::string& role, int prio, int cpu) {
        const std::string lib = std::string("LD_LIBRARY_PATH=") + argv[3 + (number & 1)], f = std::to_string(fd), p = std::to_string(rt ? prio : 0), s = std::to_string(1000003u * ++number % 2000000011u);
        const std::string shm = std::string("MB_DDF_SHM_NAME=") + shm_name, cfg = std::string("LOCKSTRESS_INI=") + ini;
        const pid_t pid = fork();
        if (pid == 0) {
            cpu_set_t set; CPU_ZERO(&set); if (cpu >= 0) { CPU_SET(cpu, &set); sched_setaffinity(0, sizeof set, &set); }
            std::string san; if (const char* e = std::getenv("TSAN_OPTIONS")) san = std::string("TSAN_OPTIONS=") + e; else if (const char* e2 = std::getenv("ASAN_OPTIONS")) san = std::string("ASAN_OPTIONS=") + e2; else san = "X=1";
            const char* env[] = {lib.c_str(), shm.c_str(), cfg.c_str(), san.c_str(), nullptr};
            execle("/proc/self/exe", "lockstress", "child", f.c_str(), role.c_str(), p.c_str(), s.c_str(), nullptr, env);
            _exit(127);
        }
        return pid;
    };
    const int prio_survivor[3] = {0, 20, 40}, prio_victim[6] = {0, 0, 10, 10, 30, 0};
    std::vector<pid_t> survivors; for (int i = 0; i < 3; ++i) { survivors.push_back(spawn(std::to_string(i), prio_survivor[i], cpus[i % cpus.size()])); while (sh->slot[i].state == 0 && waitpid(survivors[i], nullptr, WNOHANG) == 0) sleep_us(1000); }
    survivors.push_back(spawn("reader", 0, -1)); while (sh->slot[3].state == 0 && waitpid(survivors[3], nullptr, WNOHANG) == 0) sleep_us(1000);
    std::vector<pid_t> victims; for (int i = 0; i < 6; ++i) victims.push_back(spawn("victim", prio_victim[i], cpus[i % cpus.size()]));
    std::mt19937 rng(4711); int killed = 0, odd_exit = 0; bool stuck = false; const int64_t limit = 3000000000LL * slow;
    const int64_t end = now_ns() + seconds * 1000000000LL;
    for (auto& s : sh->slot) s.beat = now_ns();
    while (now_ns() < end && !stuck) {
        sleep_us((3000 + long(rng() % 12000)) * slow);
        const size_t i = rng() % victims.size(); int st = 0;
        kill(victims[i], SIGKILL); waitpid(victims[i], &st, 0);
        if (!WIFSIGNALED(st) || WTERMSIG(st) != SIGKILL) { ++odd_exit; std::printf("victim %zu ended by itself: status %x\n", i, st); }
        ++killed; victims[i] = spawn("victim", prio_victim[i], cpus[i % cpus.size()]);
        for (int k = 0; k < 4; ++k) if (now_ns() - sh->slot[k].beat > limit) { stuck = true; std::printf("%s %d made no progress for %lld s\n", k == 3 ? "reader" : "publisher", k, (long long)(limit / 1000000000)); }
    }
    for (pid_t p : victims) { kill(p, SIGKILL); waitpid(p, nullptr, 0); }
    sleep_us(100000 * slow); sh->stop = true;
    int bad_exit = 0; for (size_t i = 0; i < survivors.size(); ++i) { int st = 0; const int64_t t = now_ns(); pid_t r; while ((r = waitpid(survivors[i], &st, WNOHANG)) == 0 && now_ns() - t < limit) sleep_us(1000); if (r == 0) { kill(survivors[i], SIGKILL); waitpid(survivors[i], &st, 0); stuck = true; } if (st != 0) { ++bad_exit; std::printf("survivor %zu: status %x\n", i, st); } }
    int left = 0; for (int i = 0; i < 3; ++i) if (sh->slot[i].prio_after != 1) ++left;
    const uint64_t bad = sh->slot[3].bad; const bool ok = !stuck && !odd_exit && !bad_exit && !left && !bad && sh->slot[3].count > 0;
    std::printf("%s %s: %d publishers killed; survivors sent %llu / %llu / %llu messages, longest publish %.1f / %.1f / %.1f ms; reader got %llu, damaged %llu, overwritten %lld; priorities not given back: %d\n",
                ok ? "OK  " : "FAIL", rt ? "priorities 0-40" : "ordinary priorities", killed, (unsigned long long)sh->slot[0].count, (unsigned long long)sh->slot[1].count, (unsigned long long)sh->slot[2].count,
                sh->slot[0].worst / 1e6, sh->slot[1].worst / 1e6, sh->slot[2].worst / 1e6, (unsigned long long)sh->slot[3].count, (unsigned long long)bad, (long long)sh->slot[3].worst, left);
    unlink(ini); shm_unlink(shm_name); const std::string base = shm_name + 1; unlink(("/dev/shm/sem." + base + "_sem").c_str()); unlink(("/tmp/_" + base + ".init.lock").c_str());
    return ok ? 0 : 1;
}
