// 设置 MB_DDF 回调线程的名字、CPU 和优先级。
#pragma once

#include "MB_DDF/DDS/Subscriber.h"
#include "rt/thread.h"

namespace app {

// 带回调的订阅者由 MB_DDF 创建一个线程来执行回调。它一开始继承创建者的调度方式，
// 所以创建订阅者之后马上调用本函数，再开始发布数据。
void apply_plan(MB_DDF::DDS::Subscriber& subscriber, const rt::ThreadPlan& plan);

}  // namespace app
