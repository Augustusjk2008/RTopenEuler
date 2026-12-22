// A thread blocks in read_blocking() without a timeout; it must not stay blocked for good when
//   unsub    another thread calls unsubscribe() on the same subscriber, and messages keep coming
//   shared   a second thread reads from the same subscriber for a while and stops
//   reuse    unsubscribed as above, and a new subscriber takes the freed slot at once
//   cancel   the thread is ended with pthread_cancel() while no message arrives; others still get theirs
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Debug/Logger.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <pthread.h>
#include <string>
#include <thread>
#include <time.h>
#include <unistd.h>
using namespace MB_DDF;
static void ms(long n) { timespec t{n / 1000, (n % 1000) * 1000000}; nanosleep(&t, nullptr); }
int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "unsub";
    const std::string name = "/MB_DDF_UNSUB_" + std::to_string(getpid());
    setenv("MB_DDF_SHM_NAME", name.c_str(), 1);
    LOG_SET_LEVEL_ERROR();
    auto& core = DDS::DDSCore::instance();
    const std::string ini = "/tmp" + name + ".ini";
    { std::FILE* f = std::fopen(ini.c_str(), "w"); std::fputs("[dds]\nshared_memory_mib = 16\ndefault_topic_ring_kib = 256\n", f); std::fclose(f); }
    if (!core.initialize_from_file(ini)) return 3;
    auto pub = core.create_publisher("unsub://x");
    const int rounds = 20;
    if (mode == "cancel") {
        for (int i = 0; i < rounds; ++i) {
            auto* arg = new std::shared_ptr<DDS::Subscriber>(core.create_reader_after_current_sequence("unsub://x"));
            pthread_t t;
            pthread_create(&t, nullptr, [](void* a) -> void* {
                auto sub = *static_cast<std::shared_ptr<DDS::Subscriber>*>(a);
                for (int v;;) sub->read_blocking(&v, sizeof v, 0, false);
            }, arg);
            ms(5);
            pthread_cancel(t);
            timespec d; clock_gettime(CLOCK_REALTIME, &d); d.tv_sec += 1;
            void* result = nullptr;
            if (pthread_timedjoin_np(t, &result, &d) != 0) { std::printf("cancel round %d: the thread is STUCK\n", i + 1); std::fflush(stdout); goto failed; }
            if (result != PTHREAD_CANCELED) { std::printf("cancel round %d: unexpected thread result\n", i + 1); std::fflush(stdout); goto failed; }
            delete arg;
            auto next = core.create_reader_after_current_sequence("unsub://x");
            int v = 0; std::thread late([&] { ms(3); pub->publish(&i, sizeof i); });
            const int n = next->read_blocking(&v, sizeof v, 500000, false); late.join();
            if (n != int(sizeof v) || v != i) { std::printf("cancel round %d: the next reader got %d bytes\n", i + 1, n); std::fflush(stdout); goto failed; }
        }
        std::printf("cancel %d rounds: the thread ended every time, the next reader worked\n", rounds);
        core.shutdown();
        unlink(ini.c_str()); unlink(("/dev/shm" + name).c_str()); unlink(("/dev/shm/sem." + name.substr(1) + "_sem").c_str()); unlink(("/tmp/_" + name.substr(1) + ".init.lock").c_str());
        return 0;
    failed:
        unlink(ini.c_str()); unlink(("/dev/shm" + name).c_str()); unlink(("/dev/shm/sem." + name.substr(1) + "_sem").c_str()); unlink(("/tmp/_" + name.substr(1) + ".init.lock").c_str());
        _exit(1);
    }
    int stuck = 0;
    for (int i = 0; i < rounds && !stuck; ++i) {
        auto sub = core.create_reader_after_current_sequence("unsub://x");
        std::atomic<bool> done{false}, stop{false};
        std::thread reader([&] {
            int v = 0;
            if (mode == "shared") { while (!stop) sub->read_blocking(&v, sizeof v, 0, false); }
            else while (sub->is_subscribed()) sub->read_blocking(&v, sizeof v, 0, false);
            done = true;
        });
        std::shared_ptr<DDS::Subscriber> next;
        std::thread second;
        ms(5);
        if (mode == "shared") {
            second = std::thread([&] { int v = 0; for (int k = 0; k < 20; ++k) sub->read_blocking(&v, sizeof v, 2000, false); });
        } else {
            sub->unsubscribe();
            if (mode == "reuse") next = core.create_reader_after_current_sequence("unsub://x");
        }
        for (int k = 0; k < 60; ++k) { pub->publish(&k, sizeof k); ms(1); }
        if (second.joinable()) second.join();
        stop = true;
        for (int k = 0; k < 200 && !done; ++k) { pub->publish(&k, sizeof k); ms(1); }
        if (!done) { ++stuck; std::printf("%-6s round %d: the reader is STUCK after 200 more messages\n", mode.c_str(), i + 1); std::fflush(stdout); }
        if (stuck) { unlink(ini.c_str()); unlink(("/dev/shm" + name).c_str()); unlink(("/dev/shm/sem." + name.substr(1) + "_sem").c_str()); unlink(("/tmp/_" + name.substr(1) + ".init.lock").c_str()); _exit(1); }
        reader.join();
    }
    std::printf("%-6s %d rounds: the reader ended every time\n", mode.c_str(), rounds);
    core.shutdown();
    unlink(ini.c_str()); unlink(("/dev/shm" + name).c_str()); unlink(("/dev/shm/sem." + name.substr(1) + "_sem").c_str()); unlink(("/tmp/_" + name.substr(1) + ".init.lock").c_str());
}
