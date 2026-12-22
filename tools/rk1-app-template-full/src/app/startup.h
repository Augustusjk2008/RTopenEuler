// 启动时用到的几项：文件位置、只运行一个、清理残留的共享内存。
#pragma once

#include <string>

namespace app {

// 程序所在目录下的文件，例如 /data/app/rk1_app.log：不论从哪个目录启动，日志和数据记录都在程序旁边。
std::string beside_program(const std::string& name);

// 本程序同时只运行一个（两个一起运行会往同一批 Topic 里发布）。上一个正在退出时最多等几秒。
bool only_instance();

// 清掉上次运行残留的共享内存。
//
// MB_DDF 1.1.0：正在等待消息的进程被强行结束（停止调试、崩溃、kill -9）后，它的等待记录会留在共享内存里，
// 以后别的程序在同一 Topic 上 publish() 可能一去不返。所以启动时如果没有其他进程在用这段共享内存，就删掉重建。
void remove_unused_segment();

}  // namespace app
