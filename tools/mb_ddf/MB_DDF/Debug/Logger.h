/**
 * @file Logger.h
 * @brief 日志系统实现，提供多级别日志记录和输出功能
 * @date 2025-10-16
 * @author Jiangkai
 * 
 * 实现了一个线程安全的日志系统，支持多种日志级别、文件输出、
 * 自定义输出回调和流式日志记录。采用单例模式确保全局唯一性。
 *
 * LOG_INFO 等宏可以在实时线程里使用。普通线程的日志由它自己写到终端和文件；以下两种线程
 * 不能等终端和文件，日志只放进一个定长的无锁队列，由普通优先级的输出线程 mbddf-log 写出：
 *  - 实时线程（SCHED_FIFO、SCHED_RR、SCHED_DEADLINE）；
 *  - 正持有跨进程锁的线程（例如零拷贝发布期间），否则其他进程要陪它一起等。
 * 放进队列不加锁、不分配内存、不读写文件。队列有 512 行，满时丢弃并计数，丢了多少行会写在日志里；
 * 每行最多保留 240 字节的正文，更长的截断并以 "..." 结尾。
 */

#pragma once

#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <mutex>
#include <chrono>
#include <iomanip>
#include <ctime>
#include <unordered_map>
#include <functional>
#include <atomic>
#include <cstddef>
#include <streambuf>

namespace MB_DDF {
namespace Debug {

/**
 * @namespace ColorCodes
 * @brief ANSI颜色代码定义，用于控制台彩色输出
 */
namespace ColorCodes {
    constexpr const char* RESET   = "\033[0m";   ///< 重置颜色
    constexpr const char* GRAY    = "\033[90m";  ///< 灰色 - TRACE
    constexpr const char* CYAN    = "\033[36m";  ///< 青色 - DEBUG
    constexpr const char* GREEN   = "\033[32m";  ///< 绿色 - INFO
    constexpr const char* YELLOW  = "\033[33m";  ///< 黄色 - WARN
    constexpr const char* RED     = "\033[31m";  ///< 红色 - ERROR
    constexpr const char* MAGENTA = "\033[35m";  ///< 洋红色 - FATAL
    constexpr const char* BOLD    = "\033[1m";   ///< 粗体
}

/**
 * @enum LogLevel
 * @brief 日志级别枚举，定义了不同严重程度的日志类型
 * 
 * 日志级别从低到高排列，用于控制日志输出的详细程度。
 * 只有等于或高于设定级别的日志才会被输出。
 */
enum class LogLevel {
    TRACE,    ///< 跟踪级别，最详细的调试信息
    DEBUG,    ///< 调试级别，用于开发阶段的调试信息
    INFO,     ///< 信息级别，一般性的运行信息
    WARN,     ///< 警告级别，潜在的问题或异常情况
    ERROR,    ///< 错误级别，发生了错误但程序可以继续运行
    FATAL,    ///< 致命级别，严重错误导致程序无法继续运行
    OFF       ///< 关闭级别，不输出任何日志
};

/// 日志队列，见 Logger.cpp
namespace Detail {
constexpr std::size_t kQueuedText = 240;  ///< 队列中一行正文的最大字节数
class __attribute__((visibility("hidden"))) LogOutput;  ///< 输出线程

/// 调用线程的日志是否必须走队列
bool must_queue_log() noexcept;
/// 把一行放进队列；不加锁、不分配内存、不等待
void queue_log(LogLevel level, const char* text, std::size_t size, int line, const char* function) noexcept;
/// 输出线程没有运行而队列里有日志时，由调用者（普通线程）代为写出
void write_orphaned_logs();

/// 调用线程取得、释放了一把跨进程锁。两者之间它的日志走队列；释放最后一把之后，普通线程立即把它们写出。
void shared_lock_acquired() noexcept;
void shared_lock_released();
}

/**
 * @class Logger
 * @brief 线程安全的日志记录器类，采用单例模式实现
 * 
 * 提供多级别日志记录功能，支持控制台输出、文件输出和自定义回调输出。
 * 使用单例模式确保全局唯一性，内部使用互斥锁保证线程安全。
 * 实时线程不使用这把锁，见文件开头。
 */
class Logger {
public:
    /**
     * @typedef OutputCallback
     * @brief 自定义输出回调函数类型定义
     * 
     * 回调函数接收日志级别和格式化后的日志消息作为参数
     */
    using OutputCallback = std::function<void(LogLevel, const std::string&)>;
    
    /**
     * @brief 获取Logger单例实例
     * @return Logger的唯一实例引用
     * 
     * 使用局部静态变量实现线程安全的单例模式，
     * 保证在多线程环境下只创建一个Logger实例。
     */
    static Logger& instance() {
        static Logger logger;
        return logger;
    }

    /**
     * @brief 设置全局日志级别
     * @param level 要设置的日志级别
     * 
     * 只有等于或高于设定级别的日志才会被输出。
     * 此操作是线程安全的。
     */
    void set_level(LogLevel level) {
        level_.store(level, std::memory_order_release);
    }

    /**
     * @brief 添加自定义输出回调函数
     * @param callback 回调函数，接收日志级别和格式化消息
     *
     * 可以添加多个回调函数，每次日志输出时都会调用所有已注册的回调。
     * 普通线程的日志在该线程中调用回调；走队列的日志由输出线程，或恰好在写出队列的普通线程调用。
     * 所以回调不会在实时线程中运行，可以加锁、读写文件。
     * 回调里再写日志（包括在回调里发布消息时库写的日志）要自己防止递归；其中走队列的只写到终端和文件，不再调用回调。
     * 此操作是线程安全的。
     */
    void add_callback(OutputCallback callback) {
        std::lock_guard<std::mutex> lock(mutex_);
        callbacks_.push_back(std::move(callback));
    }

    /**
     * @brief 清除所有自定义输出回调函数
     *
     * 用于测试或需要重置日志输出目标的场景。
     * 此操作是线程安全的。
     */
    void clear_callbacks() {
        std::lock_guard<std::mutex> lock(mutex_);
        callbacks_.clear();
    }

    /**
     * @brief 设置是否启用时间戳输出
     * @param enabled true启用时间戳，false禁用时间戳
     * 
     * 控制日志输出中是否包含时间戳信息。
     * 此操作是线程安全的。
     */
    void set_timestamp_enabled(bool enabled) {
        enable_timestamp_.store(enabled, std::memory_order_relaxed);
    }

    /**
     * @brief 设置彩色输出开关
     * @param enabled true启用彩色输出，false禁用彩色输出
     * 
     * 控制日志输出是否使用ANSI颜色代码。此操作是线程安全的。
     */
    void set_color_enabled(bool enabled) {
        enable_color_.store(enabled, std::memory_order_relaxed);
    }

    /**
     * @brief 设置函数名和行号显示开关
     * @param enabled true启用函数名和行号显示，false禁用
     * 
     * 控制日志输出是否包含[函数名:行号]信息。此操作是线程安全的。
     */
    void set_function_line_enabled(bool enabled) {
        enable_function_line_.store(enabled, std::memory_order_relaxed);
    }

    /**
     * @brief 设置是否启用控制台输出
     * @param enabled true启用控制台输出，false禁用
     *
     * 当禁用时，日志仍会写入文件并触发回调。
     * 此操作是线程安全的。
     */
    void set_console_enabled(bool enabled) {
        enable_console_.store(enabled, std::memory_order_relaxed);
    }

    /**
     * @brief 设置日志文件输出
     * @param filename 日志文件路径
     * 
     * 以追加模式打开指定文件用于日志输出。
     * 如果文件不存在会自动创建，此操作是线程安全的。
     */
    void set_file_output(const std::string& filename) {
        std::lock_guard<std::mutex> lock(mutex_);
        file_.open(filename, std::ios::out | std::ios::app);
    }

    /**
     * @brief 记录日志消息
     * @param level 日志级别
     * @param message 日志消息内容
     * @param file 源文件名
     * @param line 源文件行号
     * @param function 函数名
     * 
     * 根据日志级别决定是否输出日志。输出目标包括：
     * - 控制台（WARN及以上级别输出到stderr，其他输出到stdout）
     * - 文件（如果已设置文件输出）
     * - 自定义回调函数
     *
     * 在实时线程中调用时只放进队列，由输出线程写出。
     */
    void log(LogLevel level, const std::string& message, 
             const char* file, int line, const char* function) {
        if (!should_log(level)) return;

        if (Detail::must_queue_log()) {
            Detail::queue_log(level, message.data(), message.size(), line, function);
            return;
        }
        Detail::write_orphaned_logs();
        write_line(level, format_message(level, message, file, line, function));
    }

    /**
     * @brief 启动输出线程 mbddf-log（普通优先级，CPU 亲和性与调用者相同）；已在运行时什么也不做
     *
     * DDSCore::initialize() 会调用。不使用 DDSCore 的程序请在创建实时线程之前自己调用一次；
     * 没有输出线程时，队列里的日志要等普通线程写下一条日志、调用 flush() 或进程正常退出时才写出。
     */
    void start_output_thread();

    /**
     * @brief 等待此前放进队列的日志写出；在普通线程中调用
     *
     * 输出线程卡在终端、文件或回调里时，约 1 秒后放弃。
     *
     * 用于实时线程停止之后、_exit() 之前等场合。进程正常退出（从 main 返回或调用 exit）时
     * 会自动写出；被信号杀死或调用 _exit() 时，尚未写出的日志会丢失。
     */
    void flush();

    bool should_log(LogLevel level) const {
        return level >= level_.load(std::memory_order_acquire) && level != LogLevel::OFF;
    }

    /**
     * @class LogLine
     * @brief 一行日志：日志宏创建它，用 << 写入内容，析构时输出
     *
     * 文字先放在对象内的定长缓冲区里，所以实时线程写日志全程不分配内存。普通线程写满后转入
     * std::string，长度不限；走队列的日志写满后忽略多出的部分。
     * 符号不导出，库和应用各用自己编译的一份：以后改动本类不影响已经编译好的程序。
     */
    class __attribute__((visibility("hidden"))) LogLine {
    public:
        /**
         * @brief 构造函数
         * @param logger Logger实例引用
         * @param level 日志级别
         * @param file 源文件名
         * @param line 源文件行号
         * @param function 函数名
         */
        LogLine(Logger& logger, LogLevel level,
                const char* file, int line, const char* function)
            : logger_(logger), level_(level),
              file_(file), line_(line), function_(function),
              buffer_(Detail::must_queue_log()), stream_(&buffer_) {}

        LogLine(const LogLine&) = delete;
        LogLine& operator=(const LogLine&) = delete;

        /// 输出收集到的内容；没有内容时不输出
        ~LogLine() {
            if (buffer_.empty()) return;
            if (buffer_.queued()) {
                Detail::queue_log(level_, buffer_.data(), buffer_.size(), line_, function_);
            } else {
                logger_.log(level_, buffer_.str(), file_, line_, function_);
            }
        }

        /// 写入任意类型的数据
        template <typename T>
        LogLine& operator<<(T&& value) {
            stream_ << std::forward<T>(value);
            return *this;
        }

        /// 支持 std::endl、std::flush 等标准流操纵符
        LogLine& operator<<(std::ostream& (*manip)(std::ostream&)) {
            manip(stream_);
            return *this;
        }

    private:
        class __attribute__((visibility("hidden"))) Buffer : public std::streambuf {
        public:
            explicit Buffer(bool queued) : queued_(queued) { setp(local_, local_ + sizeof(local_)); }

            bool queued() const { return queued_; }
            bool empty() const { return size() == 0 && spill_.empty(); }
            const char* data() const { return pbase(); }
            std::size_t size() const { return static_cast<std::size_t>(pptr() - pbase()); }
            std::string str() const { return spill_ + std::string(data(), size()); }

        protected:
            int_type overflow(int_type c) override {
                if (queued_) return traits_type::eof();  // 之后写入的内容由流直接忽略
                spill_.append(data(), size());
                setp(local_, local_ + sizeof(local_));
                if (traits_type::eq_int_type(c, traits_type::eof())) return traits_type::not_eof(c);
                return sputc(traits_type::to_char_type(c));
            }

        private:
            const bool queued_;
            char local_[Detail::kQueuedText + 1];  // 多一个字节，queue_log() 由此得知内容超长
            std::string spill_;
        };

        Logger& logger_;          ///< Logger实例引用
        LogLevel level_;          ///< 日志级别
        const char* file_;        ///< 源文件名
        int line_;                ///< 源文件行号
        const char* function_;    ///< 函数名
        Buffer buffer_;           ///< 收集日志内容
        std::ostream stream_;     ///< 向 buffer_ 写入的流
    };

    using LogStream = LogLine;    ///< 1.1.0 及更早版本中的名称

private:
    friend class Detail::LogOutput;

    /// 输出一行：终端和文件在锁内，回调在锁外
    void write_line(LogLevel level, const std::string& formatted, bool with_callbacks = true) {
        std::vector<OutputCallback> callbacks;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            // 输出到控制台
            if (enable_console_) {
                if (level >= LogLevel::WARN) {
                    std::cerr << formatted << std::endl;
                } else {
                    std::cout << formatted << std::endl;
                }
            }

            // 输出到文件
            if (file_.is_open()) {
                file_ << formatted << std::endl;
            }
            if (with_callbacks) callbacks = callbacks_;
        }

        // 用户回调可再次记录日志或修改回调列表。
        for (auto& cb : callbacks) {
            cb(level, formatted);
        }
    }

    /**
     * @brief 私有构造函数，实现单例模式
     * 
     * 将构造函数设为私有，防止外部直接创建实例。
     * 默认日志级别设置为INFO，默认启用时间戳输出，默认启用彩色输出，默认启用函数名和行号显示。
     */
    Logger()
        : level_(LogLevel::INFO),
          enable_timestamp_(true),
          enable_color_(true),
          enable_function_line_(true),
          enable_console_(true) {}
    
    /**
     * @brief 禁用拷贝构造函数
     * 
     * 单例模式不允许拷贝构造，确保全局唯一性。
     */
    Logger(const Logger&) = delete;
    
    /**
     * @brief 禁用赋值操作符
     * 
     * 单例模式不允许赋值操作，确保全局唯一性。
     */
    Logger& operator=(const Logger&) = delete;

    /**
     * @brief 格式化日志消息
     * @param level 日志级别
     * @param message 原始消息内容
     * @param file 源文件名（当前未使用）
     * @param line 源文件行号
     * @param function 函数名
     * @param now 写日志的时刻
     * @return 格式化后的完整日志消息字符串
     * 
     * 根据配置决定是否包含时间戳，格式化日志消息包含时间戳（可选）、
     * 日志级别、函数名、行号和消息内容。
     */
    std::string format_message(LogLevel level, const std::string& message, 
                              [[maybe_unused]]const char* file, int line, const char* function,
                              std::chrono::system_clock::time_point now = std::chrono::system_clock::now()) {
        std::ostringstream ss;
        
        // 根据配置决定是否添加时间戳
        if (enable_timestamp_) {
            auto now_time = std::chrono::system_clock::to_time_t(now);
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        now.time_since_epoch()) % 1000;
            
            std::tm tm_buf;
            localtime_r(&now_time, &tm_buf);
            ss << std::put_time(&tm_buf, "%Y-%m-%d %H:%M:%S")
            // ss << std::put_time(std::localtime(&now_time), "%Y-%m-%d %H:%M:%S")
               << '.' << std::setfill('0') << std::setw(3) << ms.count() << " ";
        }
        
        ss << "[" << level_to_string(level) << "] ";
        
        // 根据配置决定是否添加函数名和行号
        if (enable_function_line_) {
            ss << "[" << function << ":" << line << "] ";
        }
        
        ss << message;
        
        return ss.str();
    }

    /**
     * @brief 将日志级别转换为字符串
     * @param level 要转换的日志级别
     * @return 对应的字符串表示（根据颜色设置可能包含ANSI颜色代码）
     * 
     * 使用静态映射表将LogLevel枚举值转换为对应的字符串。
     * 如果启用了彩色输出，会为不同级别添加相应的颜色代码。
     * 如果级别未知，返回"UNKNOWN"。
     */
    std::string level_to_string(LogLevel level) {
        if (enable_color_) {
            // 彩色输出模式
            static const std::unordered_map<LogLevel, std::string> color_level_map = {
                {LogLevel::TRACE, std::string(ColorCodes::GRAY) + "TRACE" + ColorCodes::RESET},
                {LogLevel::DEBUG, std::string(ColorCodes::CYAN) + "DEBUG" + ColorCodes::RESET},
                {LogLevel::INFO,  std::string(ColorCodes::GREEN) + "INFO" + ColorCodes::RESET},
                {LogLevel::WARN,  std::string(ColorCodes::YELLOW) + "WARN" + ColorCodes::RESET},
                {LogLevel::ERROR, std::string(ColorCodes::RED) + "ERROR" + ColorCodes::RESET},
                {LogLevel::FATAL, std::string(ColorCodes::BOLD) + ColorCodes::MAGENTA + "FATAL" + ColorCodes::RESET}
            };
            auto it = color_level_map.find(level);
            return it != color_level_map.end() ? it->second : "UNKNOWN";
        } else {
            // 普通输出模式
            static const std::unordered_map<LogLevel, std::string> level_map = {
                {LogLevel::TRACE, "TRACE"},
                {LogLevel::DEBUG, "DEBUG"},
                {LogLevel::INFO,  "INFO"},
                {LogLevel::WARN,  "WARN"},
                {LogLevel::ERROR, "ERROR"},
                {LogLevel::FATAL, "FATAL"}
            };
            auto it = level_map.find(level);
            return it != level_map.end() ? it->second : "UNKNOWN";
        }
    }

    // 库与应用共用一个 Logger 对象，它可能由按 1.1.0 或更早的头文件编译的应用创建：
    // 以下成员的顺序、类型的大小和含义都不能改。
    std::mutex mutex_;                    ///< 互斥锁，保证线程安全
    std::atomic<LogLevel> level_;         ///< 当前日志级别
    std::atomic<bool> enable_timestamp_;  ///< 是否启用时间戳输出
    std::atomic<bool> enable_color_;      ///< 是否启用彩色输出
    std::atomic<bool> enable_function_line_; ///< 是否启用函数名和行号显示
    std::atomic<bool> enable_console_;    ///< 是否启用控制台输出
    std::ofstream file_;                  ///< 日志文件输出流
    std::vector<OutputCallback> callbacks_; ///< 自定义输出回调函数列表

    static_assert(sizeof(std::atomic<bool>) == sizeof(bool) && alignof(std::atomic<bool>) == alignof(bool),
                  "the enable flags were plain bool up to 1.1.0");
};

/**
 * @defgroup LogMacros 日志宏定义
 * @brief 提供便捷的日志记录宏，支持流式语法
 * 
 * 这些宏简化了日志记录的使用，自动捕获文件名、行号和函数名信息。
 * 使用方式类似于std::cout，支持链式操作。
 * 
 * @par 使用示例:
 * @code
 * LOG_INFO << "程序启动，版本号: " << version;
 * LOG_WARN << "内存使用率较高: " << usage << "%";
 * LOG_ERROR << "文件打开失败: " << filename;
 * @endcode
 * @{
 */

/**
 * @def LOG_TRACE
 * @brief 跟踪级别日志宏
 * 
 * 用于记录最详细的调试信息，通常在开发阶段使用。
 * 
 * @par 使用示例:
 * @code
 * LOG_TRACE << "进入函数 processData(), 参数count=" << count;
 * @endcode
 */
#define MB_DDF_LOG_STREAM(level) \
    for (bool _mb_ddf_log_once = MB_DDF::Debug::Logger::instance().should_log(level); \
         _mb_ddf_log_once; _mb_ddf_log_once = false) \
        MB_DDF::Debug::Logger::LogLine(MB_DDF::Debug::Logger::instance(), level, __FILE__, __LINE__, __func__)

#define LOG_TRACE MB_DDF_LOG_STREAM(MB_DDF::Debug::LogLevel::TRACE)

/**
 * @def LOG_DEBUG
 * @brief 调试级别日志宏
 * 
 * 用于记录调试信息，帮助开发者理解程序执行流程。
 * 
 * @par 使用示例:
 * @code
 * LOG_DEBUG << "处理数据包，大小: " << packet_size << " 字节";
 * @endcode
 */
#define LOG_DEBUG MB_DDF_LOG_STREAM(MB_DDF::Debug::LogLevel::DEBUG)

/**
 * @def LOG_INFO
 * @brief 信息级别日志宏
 * 
 * 用于记录一般性的运行信息，如程序状态变化、重要操作等。
 * 
 * @par 使用示例:
 * @code
 * LOG_INFO << "服务器启动成功，监听端口: " << port;
 * @endcode
 */
#define LOG_INFO  MB_DDF_LOG_STREAM(MB_DDF::Debug::LogLevel::INFO)

/**
 * @def LOG_WARN
 * @brief 警告级别日志宏
 * 
 * 用于记录潜在的问题或异常情况，程序可以继续运行但需要注意。
 * 
 * @par 使用示例:
 * @code
 * LOG_WARN << "配置文件不存在，使用默认配置: " << default_config;
 * @endcode
 */
#define LOG_WARN  MB_DDF_LOG_STREAM(MB_DDF::Debug::LogLevel::WARN)

/**
 * @def LOG_ERROR
 * @brief 错误级别日志宏
 * 
 * 用于记录错误信息，表示发生了错误但程序可以继续运行。
 * 
 * @par 使用示例:
 * @code
 * LOG_ERROR << "数据库连接失败，错误码: " << error_code;
 * @endcode
 */
#define LOG_ERROR MB_DDF_LOG_STREAM(MB_DDF::Debug::LogLevel::ERROR)

/**
 * @def LOG_FATAL
 * @brief 致命级别日志宏
 * 
 * 用于记录严重错误，通常导致程序无法继续运行。
 * 
 * @par 使用示例:
 * @code
 * LOG_FATAL << "内存分配失败，程序即将退出";
 * @endcode
 */
#define LOG_FATAL MB_DDF_LOG_STREAM(MB_DDF::Debug::LogLevel::FATAL)

/**
 * @def LOG_IF
 * @brief 条件日志宏
 * @param level 日志级别
 * @param condition 条件表达式，为true时才记录日志
 * 
 * 只有当条件为真时才记录日志，避免不必要的日志输出。
 * 
 * @par 使用示例:
 * @code
 * LOG_IF(MB_DDF::Debug::LogLevel::DEBUG, count > 100) << "处理的数据量较大: " << count;
 * @endcode
 */
#define LOG_IF(level, condition) \
    for (bool _mb_ddf_log_once = (condition) && MB_DDF::Debug::Logger::instance().should_log(level); \
         _mb_ddf_log_once; _mb_ddf_log_once = false) \
        MB_DDF::Debug::Logger::LogLine(MB_DDF::Debug::Logger::instance(), level, __FILE__, __LINE__, __func__)

/**
 * @defgroup LoggerConfigMacros Logger配置宏定义
 * @brief 提供便捷的Logger配置宏，简化常用设置操作
 * 
 * 这些宏简化了Logger的配置操作，避免重复输入长的命名空间和方法调用。
 * 
 * @par 使用示例:
 * @code
 * LOG_SET_LEVEL_DEBUG();        // 设置日志级别为DEBUG
 * LOG_SET_LEVEL_INFO();         // 设置日志级别为INFO
 * LOG_DISABLE_TIMESTAMP();      // 禁用时间戳输出
 * LOG_ENABLE_TIMESTAMP();       // 启用时间戳输出
 * @endcode
 * @{
 */

/**
 * @def LOG_SET_LEVEL_TRACE
 * @brief 设置日志级别为TRACE的宏
 */
#define LOG_SET_LEVEL_TRACE() MB_DDF::Debug::Logger::instance().set_level(MB_DDF::Debug::LogLevel::TRACE)

/**
 * @def LOG_SET_LEVEL_DEBUG
 * @brief 设置日志级别为DEBUG的宏
 */
#define LOG_SET_LEVEL_DEBUG() MB_DDF::Debug::Logger::instance().set_level(MB_DDF::Debug::LogLevel::DEBUG)

/**
 * @def LOG_SET_LEVEL_INFO
 * @brief 设置日志级别为INFO的宏
 */
#define LOG_SET_LEVEL_INFO() MB_DDF::Debug::Logger::instance().set_level(MB_DDF::Debug::LogLevel::INFO)

/**
 * @def LOG_SET_LEVEL_WARN
 * @brief 设置日志级别为WARN的宏
 */
#define LOG_SET_LEVEL_WARN() MB_DDF::Debug::Logger::instance().set_level(MB_DDF::Debug::LogLevel::WARN)

/**
 * @def LOG_SET_LEVEL_ERROR
 * @brief 设置日志级别为ERROR的宏
 */
#define LOG_SET_LEVEL_ERROR() MB_DDF::Debug::Logger::instance().set_level(MB_DDF::Debug::LogLevel::ERROR)

/**
 * @def LOG_SET_LEVEL_FATAL
 * @brief 设置日志级别为FATAL的宏
 */
#define LOG_SET_LEVEL_FATAL() MB_DDF::Debug::Logger::instance().set_level(MB_DDF::Debug::LogLevel::FATAL)

/**
 * @def LOG_SET_LEVEL_OFF
 * @brief 设置日志级别为OFF（关闭所有日志）的宏
 */
#define LOG_SET_LEVEL_OFF() MB_DDF::Debug::Logger::instance().set_level(MB_DDF::Debug::LogLevel::OFF)

/**
 * @def LOG_ENABLE_TIMESTAMP
 * @brief 启用时间戳输出的宏
 */
#define LOG_ENABLE_TIMESTAMP() MB_DDF::Debug::Logger::instance().set_timestamp_enabled(true)

/**
 * @def LOG_DISABLE_TIMESTAMP
 * @brief 禁用时间戳输出的宏
 */
#define LOG_DISABLE_TIMESTAMP() MB_DDF::Debug::Logger::instance().set_timestamp_enabled(false)

/**
 * @def LOG_ENABLE_COLOR
 * @brief 启用彩色输出宏
 * 
 * 调用此宏将启用日志输出的彩色显示，不同级别的日志将以不同颜色显示。
 * 
 * @par 颜色映射:
 * - TRACE: 灰色
 * - DEBUG: 青色
 * - INFO:  绿色
 * - WARN:  黄色
 * - ERROR: 红色
 * - FATAL: 粗体洋红色
 */
#define LOG_ENABLE_COLOR() MB_DDF::Debug::Logger::instance().set_color_enabled(true)

/**
 * @def LOG_DISABLE_COLOR
 * @brief 禁用彩色输出宏
 * 
 * 禁用日志输出中的ANSI颜色代码，输出纯文本格式。
 * 适用于不支持颜色的终端或需要纯文本日志的场景。
 */
#define LOG_DISABLE_COLOR() MB_DDF::Debug::Logger::instance().set_color_enabled(false)

/**
 * @def LOG_ENABLE_FUNCTION_LINE
 * @brief 启用函数名和行号显示宏
 * 
 * 启用日志输出中的[函数名:行号]信息显示。
 * 有助于调试时快速定位日志输出的源代码位置。
 */
#define LOG_ENABLE_FUNCTION_LINE() MB_DDF::Debug::Logger::instance().set_function_line_enabled(true)

/**
 * @def LOG_DISABLE_FUNCTION_LINE
 * @brief 禁用函数名和行号显示宏
 * 
 * 禁用日志输出中的[函数名:行号]信息显示。
 * 可以使日志输出更简洁，适用于生产环境或不需要详细位置信息的场景。
 */
#define LOG_DISABLE_FUNCTION_LINE() MB_DDF::Debug::Logger::instance().set_function_line_enabled(false)

/** @} */ // end of LoggerConfigMacros group

/** @} */ // end of LogMacros group

} // namespace Debug
} // namespace MB_DDF
