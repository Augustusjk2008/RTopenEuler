// Does a process killed while it waits on a topic leave the topic unusable?
//   killwait victim           subscribe with a callback and wait (to be killed)
//   killwait run [N]          new process: callback subscriber + publisher, publish N messages; HANG if publish blocks
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Debug/Logger.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <unistd.h>
#include <signal.h>
using namespace std::chrono_literals;
static std::atomic<int> g_sent{0}, g_got{0};
int main(int argc, char** argv) {
    LOG_SET_LEVEL_ERROR();
    auto& dds = MB_DDF::DDS::DDSCore::instance();
    if (!dds.initialize()) return 3;
    const char* topic = "kill://wait";
    auto cb = [](const void*, size_t, uint64_t) { ++g_got; };
    if (argc > 1 && !std::strcmp(argv[1], "victim")) {
        auto sub = dds.create_reader_after_current_sequence(topic, true, cb);
        std::printf("victim waiting pid %d\n", getpid()); std::fflush(stdout);
        for (;;) std::this_thread::sleep_for(1s);
    }
    const int n = argc > 2 ? std::atoi(argv[2]) : 20;
    auto sub = dds.create_reader_after_current_sequence(topic, true, cb);
    auto pub = dds.create_publisher(topic);
    std::this_thread::sleep_for(200ms);
    std::thread t([&] { for (int i = 0; i < n; ++i) { pub->publish(&i, sizeof i); ++g_sent; std::this_thread::sleep_for(10ms); } });
    for (int i = 0; i < 100 && g_sent < n; ++i) std::this_thread::sleep_for(50ms);
    std::printf("%s sent %d of %d, received %d\n", g_sent == n ? "OK  " : "HANG", g_sent.load(), n, g_got.load());
    std::fflush(stdout);
    if (g_sent != n) _exit(9);
    t.join();
    sub.reset(); pub.reset(); dds.shutdown();
    return 0;
}
