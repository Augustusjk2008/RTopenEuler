// Stress tests for MB_DDF 1.2.0.
//   stress wait SECONDS   processes that wait on a topic or publish to it are killed at random moments;
//                         one waiter without a timeout and one publisher must not notice.
//   stress log SECONDS    many threads log at once, holding a topic's write lock or not, while others
//                         change settings, flush and fork; every line must be printed once or reported dropped.
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/DDS/TopicRegistry.h"
#include "MB_DDF/Debug/Logger.h"
#include <atomic>
#include <bit>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <pthread.h>
#include <sched.h>
#include <random>
#include <string>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <time.h>
#include <unistd.h>
#include <vector>
using namespace MB_DDF;
static int64_t now_ns() { timespec t{}; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static void sleep_us(long us) { timespec t{us / 1000000, (us % 1000000) * 1000}; nanosleep(&t, nullptr); }

struct Shared { std::atomic<int64_t> beat, worst; std::atomic<uint64_t> count; std::atomic<bool> stop; };

static int wait_test(int seconds) {
    auto& core = DDS::DDSCore::instance();
    const char* topic = "stress://wait";
    auto* sh = static_cast<Shared*>(mmap(nullptr, 4096 * 2, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0));
    Shared& reader = sh[0]; Shared& writer = sh[1];
    reader.beat = writer.beat = now_ns();  // a survivor that is still starting is not stuck
    auto child = [&](auto body) { const pid_t p = fork(); if (p == 0) { body(); _exit(0); } return p; };
    const pid_t survivor_r = child([&] {  // waits without a timeout
        auto r = core.create_reader_after_current_sequence(topic);
        int64_t t = 0;
        reader.beat = now_ns();
        while (!reader.stop) {
            if (r->read_blocking(&t, sizeof t, 0, false) != int32_t(sizeof t)) continue;
            const int64_t late = now_ns() - t;
            if (late > reader.worst) reader.worst = late;
            reader.beat = now_ns();
            ++reader.count;
        }
    });
    const pid_t survivor_w = child([&] {
        auto w = core.create_writer(topic);
        while (!writer.stop) {
            const int64_t t = now_ns();
            w->publish(&t, sizeof t);
            const int64_t took = now_ns() - t;
            if (took > writer.worst) writer.worst = took;
            writer.beat = now_ns();
            ++writer.count;
            sleep_us(1000);
        }
    });
    std::mt19937 rng(12345);
    std::vector<pid_t> victims;
    int killed_waiters = 0, killed_writers = 0;
    auto spawn = [&](bool waits) {
        return child([&, waits] {
            LOG_SET_LEVEL_OFF();
            if (waits) {
                auto r = core.create_reader_after_current_sequence(topic);
                char b[64];
                for (;;) r->read_blocking(b, sizeof b, 0, false);
            }
            auto w = core.create_writer(topic);
            for (;;) { const int64_t t = now_ns(); w->publish(&t, sizeof t); }
        });
    };
    const int64_t end = now_ns() + seconds * 1000000000LL;
    bool stuck = false;
    std::vector<bool> kinds;
    for (int i = 0; i < 6; ++i) { kinds.push_back(i < 5); victims.push_back(spawn(i < 5)); }
    while (now_ns() < end && !stuck) {
        sleep_us(500 + rng() % 4000);
        const size_t i = rng() % victims.size();
        kill(victims[i], SIGKILL);
        waitpid(victims[i], nullptr, 0);
        (kinds[i] ? killed_waiters : killed_writers)++;
        victims[i] = spawn(kinds[i]);
        const int64_t now = now_ns();
        stuck = now - writer.beat > 2000000000LL || now - reader.beat > 2000000000LL;
    }
    for (pid_t p : victims) { kill(p, SIGKILL); waitpid(p, nullptr, 0); }
    sleep_us(200000);
    const int64_t now = now_ns();
    stuck = stuck || now - writer.beat > 100000000LL || now - reader.beat > 100000000LL;
    reader.stop = true; sleep_us(5000); writer.stop = true;
    int sr = 0, sw = 0;
    sleep_us(50000);
    kill(survivor_r, SIGKILL); waitpid(survivor_r, &sr, 0); kill(survivor_w, SIGKILL); waitpid(survivor_w, &sw, 0);
    uint32_t word = 0;  // generation and flags, see RingSyncState
    {
        const int fd = shm_open(getenv("MB_DDF_SHM_NAME"), O_RDWR, 0);
        struct stat st{}; fstat(fd, &st);
        auto* base = static_cast<char*>(mmap(nullptr, st.st_size, PROT_READ, MAP_SHARED, fd, 0));
        auto* meta = reinterpret_cast<DDS::TopicMetadata*>(base + sizeof(DDS::TopicRegistryHeader));
        for (int i = 0; i < 128; ++i) {
            // locate the metadata by name rather than by private offsets
            char* found = static_cast<char*>(memmem(base, 256 * 1024, topic, strlen(topic) + 1));
            meta = reinterpret_cast<DDS::TopicMetadata*>(found - offsetof(DDS::TopicMetadata, topic_name));
            break;
        }
        char* sync = base + meta->ring_buffer_offset + DDS::RingBuffer::metadata_size_bytes() - 64;
        std::memcpy(&word, sync + sizeof(pthread_mutex_t), 4);
    }
    std::printf("%s killed %d waiters and %d publishers; survivor read %llu messages (worst delay %.2f ms), survivor wrote %llu "
                "(worst publish %.2f ms); notify word: generation %u, flags %u\n",
                stuck ? "STUCK" : "OK   ", killed_waiters, killed_writers, (unsigned long long)reader.count, reader.worst / 1e6,
                (unsigned long long)writer.count, writer.worst / 1e6, word / 4, word % 4);
    return stuck ? 1 : 0;
}

static int log_test(int seconds, bool with_direct) {
    auto& core = DDS::DDSCore::instance();
    auto& logger = Debug::Logger::instance();
    logger.set_console_enabled(false);
    logger.set_file_output("/dev/null");
    std::atomic<uint64_t> written{0}, direct{0}, came{0}, dropped{0}, damaged{0}, library{0};
    logger.add_callback([&](Debug::LogLevel, const std::string& line) {
        const size_t at = line.find("line ");
        const size_t rep = line.find(" log lines dropped");
        if (rep != std::string::npos) dropped += std::strtoull(line.c_str() + line.rfind(' ', rep - 1) + 1, nullptr, 10);
        else if (at != std::string::npos) { ++came; if (line.compare(line.size() - 4, 4, " end") != 0) ++damaged; }
        else if (line.find("Registered topic") != std::string::npos || line.find("set_publisher") != std::string::npos) ++library;
        else { ++damaged; if (damaged < 5) std::fprintf(stderr, "damaged: <%s>\n", line.c_str()); }
        thread_local int depth = 0;
        if (depth == 0) { ++depth; LOG_TRACE << "nested"; --depth; }
    });
    std::atomic<bool> stop{false};
    // Nobody logs before the three writers exist: the lines the library logs while it creates them (two each) could
    // otherwise be dropped, and those are not in this program's own count.
    std::atomic<int> ready{0};
    auto wait_for_writers = [&] { while (ready < 3) sleep_us(100); };
    std::vector<std::thread> threads;
    for (int t = 0; t < 3; ++t)
        threads.emplace_back([&, t] {
            auto w = core.create_writer("stress://log" + std::to_string(t));
            ++ready;
            wait_for_writers();
            uint64_t i = 0;
            while (!stop) {
                auto m = w->begin_message(16);
                for (int k = 0; k < 20; ++k, ++i) { LOG_INFO << "line " << t << ' ' << i << ' ' << 0.25 * i << " end"; ++written; }
                m.cancel();
                if (i % 200 == 0) sleep_us(300);
            }
        });
    for (int t = 0; with_direct && t < 2; ++t)
        threads.emplace_back([&, t] {
            wait_for_writers();
            for (uint64_t i = 0; !stop; ++i) { LOG_WARN << "line direct " << t << ' ' << i << " end"; ++direct; if (i % 50 == 0) sleep_us(200); }
        });
    for (int t = 0; t < 2; ++t)
        threads.emplace_back([&, t] {
            sched_param sp{}; sp.sched_priority = 40 + t;
            if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0) return;
            wait_for_writers();
            for (uint64_t i = 0; !stop; ++i) { LOG_WARN << "line realtime " << t << ' ' << i << " end"; ++written; if (i % 20 == 0) sleep_us(1000); }
        });
    threads.emplace_back([&] {
        for (int i = 0; !stop; ++i) {
            logger.set_color_enabled(i & 1); logger.set_timestamp_enabled(i & 2); logger.set_function_line_enabled(i & 4);
            sleep_us(700);
        }
    });
    threads.emplace_back([&] { while (!stop) { logger.flush(); logger.start_output_thread(); sleep_us(500); } });
    // A child of a multi-threaded process inherits every lock another thread held at the fork. The logger takes
    // its own locks before the fork, but not DDSCore's (held while a writer is created) nor glibc's time-zone
    // lock (held in localtime() by an ordinary thread that writes directly); 1.1.0 has the same limits. So fork
    // only once the writers exist, and only in the run without such threads.
    wait_for_writers();
    int forks = 0, bad_children = 0;
    auto* stage = static_cast<std::atomic<int>*>(mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0));
    const int64_t end = now_ns() + seconds * 1000000000LL;
    while (now_ns() < end) {
#ifndef NO_FORK
        if (!with_direct) {
        *stage = 0;
        const pid_t p = fork();
        if (p == 0) {
            alarm(5);
            prctl(PR_SET_PTRACER, PR_SET_PTRACER_ANY);  // lets the parent call a debugger
            *stage = 1;
            logger.clear_callbacks();
            *stage = 2;
            auto w = core.create_writer("stress://log0");
            *stage = 3;
            for (int i = 0; i < 3; ++i) { auto m = w->begin_message(16); LOG_INFO << "child line " << i << " end"; m.cancel(); }
            *stage = 4;
            logger.start_output_thread();
            *stage = 5;
            { auto m = w->begin_message(16); LOG_INFO << "child line end"; m.cancel(); }
            *stage = 6;
            logger.flush();
            _exit(0);
        }
        int st = 0;
        for (int waited = 0; waitpid(p, &st, WNOHANG) != p; ++waited) {
            sleep_us(1000);
            if (waited != 2000 || !getenv("STRESS_GDB")) continue;
            const std::string gdb = "timeout 3 gdb -nx -p " + std::to_string(p) + " -batch -ex 'bt 25' 2>/dev/null | grep -E '^#' | cut -c1-150 >&2";
            if (std::system(gdb.c_str())) {}
        }
        ++forks; if (st != 0) { ++bad_children; std::fprintf(stderr, "child of fork %d failed (status %x) in stage %d\n", forks, st, int(*stage)); }
        }
#endif
        sleep_us(3000);
    }
    stop = true;
    for (auto& t : threads) t.join();
    logger.flush();
    const bool ok = came + dropped == written + direct && library == 6 && damaged == 0 && bad_children == 0;
    std::fprintf(stderr, "%s queued %llu + direct %llu lines; came out %llu, reported dropped %llu, damaged %llu, lines of the library %llu of 6; %d forks, %d children failed\n",
                 ok ? "OK   " : "WRONG", (unsigned long long)written, (unsigned long long)direct, (unsigned long long)came,
                 (unsigned long long)dropped, (unsigned long long)damaged, (unsigned long long)library, forks, bad_children);
    logger.clear_callbacks();
    return ok ? 0 : 1;
}

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    const int seconds = argc > 2 ? std::atoi(argv[2]) : 10;
    static std::string name = "/MB_DDF_STRESS_" + std::to_string(getpid());
    setenv("MB_DDF_SHM_NAME", name.c_str(), 1);
    LOG_SET_LEVEL_ERROR();
    auto& core = DDS::DDSCore::instance();
    const std::string ini = "/tmp" + name + ".ini";
    { std::FILE* f = std::fopen(ini.c_str(), "w"); std::fputs("[dds]\nshared_memory_mib = 16\ndefault_topic_ring_kib = 256\n", f); std::fclose(f); }
    int rc = 3;
    if (core.initialize_from_file(ini)) {
        if (mode == "log") LOG_SET_LEVEL_INFO();
        rc = mode == "wait" ? wait_test(seconds) : mode == "log" ? log_test(seconds, argc < 4) : 2;
        core.shutdown();
    }
    unlink(ini.c_str()); shm_unlink(name.c_str()); unlink(("/dev/shm/sem." + name.substr(1) + "_sem").c_str()); unlink(("/tmp/_" + name.substr(1) + ".init.lock").c_str());
    return rc;
}
