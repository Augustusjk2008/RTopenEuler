// 启动时用到的几项：文件位置、只运行一个、重建共享内存。
#pragma once

#include <string>

namespace app {

// 程序所在目录下的文件，例如 /data/app/rk1_app.log：不论从哪个目录启动，日志和数据记录都在程序旁边。
std::string beside_program(const std::string& name);

// 本程序同时只运行一个（两个一起运行会往同一批 Topic 里发布）。上一个正在退出时最多等几秒。
bool only_instance();

// 没有其他进程在用共享内存时，删掉以前留下的，由 MB_DDF 重新创建。
//
// 使用共享内存的程序都退出后，它仍然保留。重新创建后，以前的 Topic 和消息不再占地方；改过 dds.ini 中的大小，
// 或者换了共享内存布局不同的 MB_DDF 版本之后，也不会因为旧的共享内存而启动失败。
void remove_unused_segment();

}  // namespace app
