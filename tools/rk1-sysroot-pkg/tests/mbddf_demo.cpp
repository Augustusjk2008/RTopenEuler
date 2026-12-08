// mbddf-demo: the smallest MB_DDF application.
//   mbddf-demo sub        print every message on topic "demo://hello" (Ctrl+C to quit)
//   mbddf-demo pub [N]    publish N messages (default 10), one every 100 ms
//   mbddf-demo            publish 3 messages and read them back in the same process
#include "MB_DDF/DDS/DDSCore.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <unistd.h>

int main(int argc, char** argv) {
    const std::string role = argc > 1 ? argv[1] : "";
    auto& dds = MB_DDF::DDS::DDSCore::instance();
    if (!dds.initialize()) {  // reads /etc/mb_ddf/dds.ini, or uses the built-in defaults
        std::fprintf(stderr, "DDSCore::initialize failed\n");
        return 1;
    }
    int status = 0;
    if (role == "pub") {
        auto pub = dds.create_publisher("demo://hello");
        const int n = argc > 2 ? std::atoi(argv[2]) : 10;
        for (int i = 0; pub && i < n; ++i) {
            char text[64];
            const int len = std::snprintf(text, sizeof text, "hello %d", i);
            pub->publish(text, size_t(len));
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    } else if (role == "sub") {
        auto sub = dds.create_subscriber("demo://hello", true, [](const void* data, size_t size, uint64_t) {
            std::printf("received: %.*s\n", int(size), static_cast<const char*>(data));
            std::fflush(stdout);
        });
        std::printf("waiting on topic demo://hello, Ctrl+C to quit\n");
        for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
    } else {
        // Self-check in one process: a subscriber created first, then three messages. A topic keeps
        // the messages of earlier runs in shared memory: only those carrying this process's id count.
        std::atomic<int> received{0};
        const std::string tag = "pid " + std::to_string(::getpid()) + " message ";
        auto sub = dds.create_subscriber("demo://selfcheck", true, [&received, &tag](const void* data, size_t size, uint64_t) {
            const std::string text(static_cast<const char*>(data), size);
            if (text.compare(0, tag.size(), tag) != 0) return;
            std::printf("received: %s\n", text.c_str());
            std::fflush(stdout);
            ++received;
        });
        auto pub = dds.create_publisher("demo://selfcheck");
        for (int i = 0; pub && i < 3; ++i) {
            const std::string text = tag + std::to_string(i);
            pub->publish(text.data(), text.size());
        }
        for (int i = 0; i < 50 && received < 3; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::printf("MB_DDF %s: %d of 3 messages received\n", received >= 3 ? "OK" : "FAILED", received.load());
        status = received >= 3 ? 0 : 1;
    }
    dds.shutdown();
    return status;
}
