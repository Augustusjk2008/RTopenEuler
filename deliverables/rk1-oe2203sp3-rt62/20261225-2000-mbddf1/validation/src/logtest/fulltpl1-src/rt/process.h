// 整个进程的实时设置，main 开头、创建其他线程之前调用。
#pragma once

#include <vector>

namespace rt {

// 锁定内存，并让 malloc 不再把内存还给内核。之后运行中不会因为缺页多等几十微秒到几毫秒。
bool lock_memory();

// 主线程以及此后创建的、没有另外指定 CPU 的线程（含库内部的线程）只在这些 CPU 上运行。
void confine_to_cpus(const std::vector<int>& cpus);

// 对象存在期间，空闲的核不进入深度睡眠。从深度睡眠醒来要多等几十到上百微秒，低频或事件触发的实时线程最明显。
// 代价是空闲功耗和温度略高。只影响运行期间，进程结束自动恢复。
class DeepSleepBlocker {
public:
    explicit DeepSleepBlocker(bool enable);
    ~DeepSleepBlocker();
    DeepSleepBlocker(const DeepSleepBlocker&) = delete;
    DeepSleepBlocker& operator=(const DeepSleepBlocker&) = delete;

private:
    int fd_{-1};
};

// 检查内核和调频设置是否适合实时运行，不合适的逐条告警。
void check_system(const std::vector<int>& realtime_cpus);

// 打印本进程每个线程实际的调度策略、优先级和可用 CPU，用来核对线程表是否生效。
void print_threads();

}  // namespace rt
