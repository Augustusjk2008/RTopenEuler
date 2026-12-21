// hello_mbddf: the smallest MB_DDF application, linked against libMB_DDF.so.
//   hello_mbddf sub        print every message on topic "hello://world" (Ctrl+C to quit)
//   hello_mbddf pub [N]    publish N messages (default 10), one every 100 ms
// Build on the PC with the RK1 SDK (see README.md):
//   $CXX -std=c++17 -O2 hello_mbddf.cpp -I<bundle>/include -L<bundle>/lib -lMB_DDF -pthread -o hello_mbddf
#include "MB_DDF/DDS/DDSCore.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

int main(int argc, char** argv) {
    const std::string role = argc > 1 ? argv[1] : "";
    auto& dds = MB_DDF::DDS::DDSCore::instance();
    if (!dds.initialize()) {  // reads /etc/mb_ddf/dds.ini, or uses the built-in defaults
        std::fprintf(stderr, "DDSCore::initialize failed\n");
        return 1;
    }
    if (role == "pub") {
        auto pub = dds.create_publisher("hello://world");
        const int n = argc > 2 ? std::atoi(argv[2]) : 10;
        for (int i = 0; pub && i < n; ++i) {
            char text[64];
            const int len = std::snprintf(text, sizeof text, "hello %d", i);
            pub->publish(text, size_t(len));
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    } else if (role == "sub") {
        // A new subscriber first receives the messages the topic still holds, then new ones.
        auto sub = dds.create_subscriber("hello://world", true, [](const void* data, size_t size, uint64_t) {
            std::printf("received: %.*s\n", int(size), static_cast<const char*>(data));
            std::fflush(stdout);
        });
        std::printf("waiting on topic hello://world, Ctrl+C to quit\n");
        for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
    } else {
        std::fprintf(stderr, "usage: hello_mbddf pub [N] | sub\n");
        return 2;
    }
    dds.shutdown();
    return 0;
}
