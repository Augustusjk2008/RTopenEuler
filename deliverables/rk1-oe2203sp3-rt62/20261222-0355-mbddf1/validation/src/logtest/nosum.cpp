// One sensor sample without a checksum. rt-control is the only reader of this topic, so the library's
// "published without checksum" warning is always logged by that real-time thread.
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Debug/Logger.h"
#include "app_config.h"
#include "messages.h"
#include "rt/clock.h"
#include <cstdio>
#include <unistd.h>
int main() {
    LOG_SET_LEVEL_ERROR();
    auto& dds = MB_DDF::DDS::DDSCore::instance();
    if (!dds.initialize()) return 1;
    auto p = dds.create_publisher(cfg::kTopicSensor, false);
    std::puts("ready"); std::fflush(stdout);
    while (access("stop", F_OK) != 0) {
        msg::SensorSample s{};
        s.t_sample_ns = rt::now_ns();
        if (!p->publish(&s, sizeof s)) return 2;
        usleep(20000);
    }
    p.reset();
    dds.shutdown();
}
