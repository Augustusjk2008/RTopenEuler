// 日志：终端 + 文件，WARN 及以上另外发布到 log://events，其他进程和其他板子也能看到。
#pragma once

namespace app {

void setup_logging(bool to_file);

// 创建和注销发布者、订阅者时，MB_DDF 会打印许多 INFO 行。这个对象存在期间只显示 WARN 及以上。
class QuietScope {
public:
    QuietScope();
    ~QuietScope();
    QuietScope(const QuietScope&) = delete;
    QuietScope& operator=(const QuietScope&) = delete;
};

// DDS 初始化之后、关闭之前调用
void start_event_topic();
void stop_event_topic();

}  // namespace app
