#include "app/dds_thread.h"

#include "MB_DDF/Debug/Logger.h"

namespace app {

void apply_plan(MB_DDF::DDS::Subscriber& subscriber, const rt::ThreadPlan& plan) {
    std::thread* worker = subscriber.get_thread();
    if (worker == nullptr) return;  // 没有回调的订阅者没有自己的线程
    rt::set_thread_name(worker->native_handle(), plan.name);
    // 一定要写明优先级：bind_to_cpu(cpu) 省略它时会用 SCHED_FIFO 99，压过内核自己的线程。
    if (subscriber.bind_to_cpu(plan.cpu, plan.priority, plan.policy)) return;
    LOG_WARN << plan.name << ": running with normal priority";
    subscriber.bind_to_cpu(plan.cpu, 0, SCHED_OTHER);
}

}  // namespace app
