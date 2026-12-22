// 看门狗：一个只做检查的线程。被监视的计数连续 2 秒没有增加，就打印是谁停住了，并结束进程。
//
// 它自己不发布、不订阅、不等任何锁，也不等终端，所以别的线程都卡住时它仍然能工作。
// 时间按检查次数算，不看钟：在调试器里停住再久，恢复运行后也不会误报。
// 只监视必须一直运行的线程。主线程不在其中：终端窗口被暂停时它可能停在打印上，不该因此结束控制程序。
//
// 结束进程时来不及让执行器回到安全状态。真实设备的执行器应当自带保护：一段时间收不到指令就自行停止。
#pragma once

#include "rt/thread.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <vector>

namespace app {

class Watchdog {
public:
    ~Watchdog();

    // start() 之前登记。counter 返回一个只要线程正常就会不断增加的数，例如循环次数
    void watch(const char* name, std::function<std::uint64_t()> counter);
    bool start(const rt::ThreadPlan& plan);

    // 开始停止程序时调用：不再检查各计数，改为限定收尾时间，10 秒内停不下来就强行结束
    void begin_shutdown();

private:
    struct Item {
        const char* name;
        std::function<std::uint64_t()> counter;
        std::uint64_t last;
        int unchanged;
    };
    void run();

    std::vector<Item> items_;
    std::atomic<bool> shutting_down_{false};
    std::atomic<bool> stop_{false};
    rt::Thread thread_;
};

}  // namespace app
