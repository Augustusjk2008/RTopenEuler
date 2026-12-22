// 在另一个进程里运行的小工具：与主程序只通过 Topic 打交道。
#pragma once

#include <cstdint>
#include <string>

namespace app {

int command_set(float angle_deg);                    // 发布一个目标角度
int command_monitor(int seconds);                    // 列出 Topic，显示状态和告警
int command_dump(const std::string& path, std::uint64_t first, std::uint64_t count);  // 数据记录导出为 JSON

}  // namespace app
