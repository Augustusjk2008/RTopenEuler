#include "rt/thread.h"

#include "MB_DDF/Debug/Logger.h"

#include <cerrno>
#include <cstring>
#include <string>
#include <utility>

namespace rt {
namespace {

int create(pthread_t& handle, std::size_t stack_kib, int policy, int priority, int cpu,
           void* (*entry)(void*), void* argument) {
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, stack_kib * 1024);
    // 默认继承创建者的调度方式；改成 EXPLICIT，下面设置的策略和优先级才生效。
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&attr, policy);
    sched_param param{};
    param.sched_priority = priority;
    pthread_attr_setschedparam(&attr, &param);
    if (cpu >= 0 && cpu < CPU_SETSIZE) {
        cpu_set_t cpus;
        CPU_ZERO(&cpus);
        CPU_SET(cpu, &cpus);
        pthread_attr_setaffinity_np(&attr, sizeof cpus, &cpus);
    }
    const int error = pthread_create(&handle, &attr, entry, argument);
    pthread_attr_destroy(&attr);
    return error;
}

}  // namespace

bool Thread::start(const ThreadPlan& plan, std::function<void()> body) {
    join();
    body_ = std::move(body);
    int policy = plan.policy;
    int priority = plan.priority;
    int cpu = plan.cpu;
    for (;;) {
        const int error = create(handle_, plan.stack_kib, policy, priority, cpu, &Thread::entry, this);
        if (error == 0) {
            started_ = true;
            set_thread_name(handle_, plan.name);
            return true;
        }
        if (error == EPERM && policy != SCHED_OTHER) {
            LOG_WARN << plan.name << ": real-time scheduling not permitted (run as root), using normal priority";
            policy = SCHED_OTHER;
            priority = 0;
        } else if (error == EINVAL && cpu >= 0) {
            LOG_WARN << plan.name << ": CPU " << cpu << " is not available, thread not bound";
            cpu = -1;
        } else {
            LOG_ERROR << plan.name << ": cannot create thread: " << std::strerror(error);
            return false;
        }
    }
}

void Thread::join() {
    if (started_) {
        pthread_join(handle_, nullptr);
        started_ = false;
    }
}

void* Thread::entry(void* self) {
    static_cast<Thread*>(self)->body_();
    return nullptr;
}

void set_thread_name(pthread_t thread, const char* name) {
    pthread_setname_np(thread, std::string(name).substr(0, 15).c_str());
}

}  // namespace rt
