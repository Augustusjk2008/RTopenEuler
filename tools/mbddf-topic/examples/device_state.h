// 例子用的状态镜像：与《MB_DDF 上层 Topic 框架设计》5.2 的例子相同。写入者和读取者包含同一个头文件。
#pragma once

#include "mbddf_topic.h"

/// 例：一个设备的状态镜像。镜像头之后分三个块，每个块是 8 字节的整数倍。
struct DeviceFast {            // 每次更新都变
    double value[3];
};
struct DeviceSlow {            // 偶尔变
    uint8_t mode;              // 0 未知，1 待机，2 运行，3 故障
    uint8_t reserved0[3];
    uint32_t fault_bits;
    uint32_t counter;
    uint32_t reserved1;
};
struct DeviceConfig {          // 设置后基本不变
    float limit[4];
    uint8_t reserved[16];
};
struct DeviceState {
    bus::ImageHead head;       // 偏移  0，长  8
    DeviceFast fast;           // 偏移  8，长 24
    DeviceSlow slow;           // 偏移 32，长 16
    DeviceConfig config;       // 偏移 48，长 32
};
static_assert(sizeof(DeviceState) == 80 && offsetof(DeviceState, fast) == 8 && offsetof(DeviceState, slow) == 32 &&
                  offsetof(DeviceState, config) == 48,
              "DeviceState 的布局变了：同步修改 schema 和字段表");

/// 例：“故障出现”事件（事件号 0x0100）的消息体。
struct FaultEvent {
    uint32_t fault_bits;
    uint32_t reserved;
};
constexpr uint16_t EVENT_FAULT = 0x0100;
