// 与设备打交道的代码集中在这里。现在是一台仿真的电机，不接任何硬件就能看到闭环效果；
// 换成真实设备时只改 hardware.cpp：open() 里打开并配置设备，read()、write() 里收发。
//
// read() 和 write() 在实时线程里每周期调用一次，里面不要打印、不要分配内存、不要重复打开设备。
#pragma once

#include <atomic>
#include <cstdint>

namespace app {

class Hardware {
public:
    struct Reading {
        float angle_deg;
        float rate_dps;
    };

    bool open();
    Reading read();             // 只由采样线程调用
    void write(float torque);   // 由执行器回调线程调用；停止时主线程写 0

private:
    std::atomic<float> torque_{0.0F};
    std::int64_t last_ns_{0};
    double angle_deg_{0.0};
    double rate_dps_{0.0};
};

}  // namespace app
