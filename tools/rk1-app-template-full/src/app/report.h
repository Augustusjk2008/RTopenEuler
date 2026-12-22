// 启动时的自检信息和结束时的实时性报告。
#pragma once

#include "app/motor_loop.h"

namespace app {

void print_self_check();
void print_report(const MotorLoop::Report& report);

}  // namespace app
