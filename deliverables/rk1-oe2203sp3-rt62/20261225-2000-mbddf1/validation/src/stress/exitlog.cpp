// The process ends right after lines went into the queue; a second thread is still logging while exit() runs.
// The callback uses a global object, which must still exist when it is called.
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Debug/Logger.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>
struct Sink { std::vector<std::string> lines{std::string("begin")}; bool alive{true}; ~Sink() { alive = false; lines.clear(); } } g_sink;
int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    LOG_DISABLE_TIMESTAMP();
    auto& core = MB_DDF::DDS::DDSCore::instance();
    const std::string ini = std::string("/tmp") + getenv("MB_DDF_SHM_NAME") + ".ini";
    { std::FILE* f = std::fopen(ini.c_str(), "w"); std::fputs("[dds]\nshared_memory_mib = 4\ndefault_topic_ring_kib = 64\n", f); std::fclose(f); }
    LOG_SET_LEVEL_WARN();
    if (mode != "nodds" && !core.initialize_from_file(ini)) return 3;
    unlink(ini.c_str());
    static MB_DDF::DDS::DDSCore& c = core;
    if (mode == "nodds") {
        MB_DDF::Debug::Detail::shared_lock_acquired();  // what holding a topic lock does; no output thread is running
        for (int i = 0; i < 100; ++i) LOG_WARN << "last line " << i;
        return 0;
    }
    MB_DDF::Debug::Logger::instance().add_callback([](MB_DDF::Debug::LogLevel, const std::string& s) {
        if (!g_sink.alive) { std::fputs("CALLBACK AFTER THE GLOBAL WAS DESTROYED\n", stderr); _exit(9); }
        if (g_sink.lines.size() < 5000) g_sink.lines.push_back(s);
    });
    auto w = c.create_writer("exit://log");
    if (mode == "busy")
        std::thread([] { auto x = c.create_writer("exit://busy"); if (!x) return; for (;;) { auto m = x->begin_message(16); LOG_WARN << "busy"; m.cancel(); } }).detach();
    if (mode == "rtbusy")
        std::thread([] {
            sched_param sp{}; sp.sched_priority = 50;
            if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0) _exit(8);
            for (;;) { LOG_WARN << "busy real-time line"; usleep(100); }
        }).detach();
    auto* m = new MB_DDF::DDS::Publisher::WritableMessage(w->begin_message(16));  // never released: the lines stay queued
    (void)m;
    for (int i = 0; i < 100; ++i) LOG_WARN << "last line " << i;
    std::exit(0);
}
