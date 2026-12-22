#include "app/hardware.h"

#include "rt/clock.h"

#include <algorithm>

namespace app {

// 真实设备的写法举例：
//   SPI   open("/dev/spidev0.0")，ioctl(SPI_IOC_WR_MODE、SPI_IOC_WR_MAX_SPEED_HZ)；read() 里 ioctl(SPI_IOC_MESSAGE(1), ...)
//   CAN   socket(PF_CAN, SOCK_RAW, CAN_RAW)，bind 到 can0；write() 里 ::write(fd, &frame, sizeof frame)
//   串口  open("/dev/ttyS1", O_RDWR | O_NOCTTY)，用 termios 设波特率和 raw 模式
bool Hardware::open() {
    last_ns_ = rt::now_ns();
    return true;
}

// 仿真电机：一阶惯性加恒定负载。torque = 1 时稳态转速 720 度/秒。
Hardware::Reading Hardware::read() {
    constexpr double kSpeedPerTorque = 720.0;
    constexpr double kTimeConstant = 0.05;
    constexpr double kLoad = 0.05;
    const std::int64_t now = rt::now_ns();
    const double dt = std::clamp(static_cast<double>(now - last_ns_) * 1e-9, 0.0, 0.01);
    last_ns_ = now;
    const double drive = static_cast<double>(torque_.load(std::memory_order_relaxed)) - kLoad;
    rate_dps_ += dt * (drive * kSpeedPerTorque - rate_dps_) / kTimeConstant;
    angle_deg_ += dt * rate_dps_;
    return {static_cast<float>(angle_deg_), static_cast<float>(rate_dps_)};
}

void Hardware::write(float torque) { torque_.store(torque, std::memory_order_relaxed); }

}  // namespace app
