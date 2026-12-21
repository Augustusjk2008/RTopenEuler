/**
 * @file ChronoHelper.cpp
 * @brief 高精度计时与区间统计工具实现
 * @date 2025-10-19
 * @author Jiangkai
 */

#include "MB_DDF/Timer/ChronoHelper.h"
#include <iomanip>
#include <iostream>
#include <algorithm>
#include <sstream>
#include <vector>
#include <cmath>

namespace MB_DDF {
namespace Timer {
    
// 静态成员初始化
thread_local int ChronoHelper::call_depth = 0;
std::unordered_map<unsigned, ChronoHelper::Clock::time_point> ChronoHelper::start_times;

// 区间统计相关静态成员初始化
std::unordered_map<int, ChronoHelper::Stats> ChronoHelper::stats_map;
std::unordered_map<int, long long> ChronoHelper::expected_interval_map;
long long ChronoHelper::REPORT_INTERVAL = 1000000; // 1秒（1000000微秒）
ChronoHelper::Clock::time_point ChronoHelper::common_last_report_time = ChronoHelper::Clock::now();
bool ChronoHelper::off = false;
bool ChronoHelper::overwrite_output = false;
bool ChronoHelper::report_header_printed = false;
std::string ChronoHelper::last_report_rows;
std::string ChronoHelper::last_output;

// 计算时间差（微秒）
long long ChronoHelper::time_diff_us(const Clock::time_point& start, const Clock::time_point& end) {
    return std::chrono::duration_cast<std::chrono::microseconds>(end - start).count();
}

// 计算1秒内的平均循环时间
long long ChronoHelper::calculate_average_interval(Stats& s) {
    if (s.recent_intervals.empty()) return 0;
    long long total_interval = 0;
    for (const auto& entry : s.recent_intervals) {
        total_interval += entry.second;
    }
    if (total_interval % s.recent_intervals.size() != 0) {
        return total_interval / s.recent_intervals.size() + 1;
    } else {
        return total_interval / s.recent_intervals.size();
    }
}

// 清理超过1秒的历史数据
void ChronoHelper::clean_old_intervals(Stats& s, const Clock::time_point& now) {
    if (s.recent_intervals.empty()) return;
    while (!s.recent_intervals.empty()) {
        const auto& oldest = s.recent_intervals.front();
        if (time_diff_us(oldest.first, now) > 1000000) {
            s.recent_intervals.pop_front();
        } else {
            break;
        }
    }
}

// 计算百分位数
long long ChronoHelper::calculate_percentile(const std::vector<long long>& sorted_jitters, double percentile) {
    if (sorted_jitters.empty()) return 0;
    
    if (percentile <= 0.0) return sorted_jitters.front();
    if (percentile >= 1.0) return sorted_jitters.back();
    
    // 使用线性插值方法计算百分位数
    double position = percentile * (sorted_jitters.size() - 1);
    size_t lower_index = static_cast<size_t>(std::floor(position));
    size_t upper_index = static_cast<size_t>(std::ceil(position));
    
    if (lower_index == upper_index) {
        return sorted_jitters[lower_index];
    }
    
    // 线性插值
    double fraction = position - lower_index;
    return static_cast<long long>((1.0 - fraction) * sorted_jitters[lower_index] + 
                                  fraction * sorted_jitters[upper_index]);
}

// 处理所有统计器的报告
std::string ChronoHelper::report_all(const Clock::time_point& now) {
    // 记录报告开始时间，用于剔除计算耗时
    auto report_start_time = Clock::now();
    constexpr int timer_column_width = 7;
    constexpr int period_column_width = 11;
    constexpr int max_column_width = 8;
    constexpr int average_column_width = 10;
    constexpr int p99_column_width = 10;
    constexpr int p95_column_width = 8;
    constexpr int p70_column_width = 8;
    
    common_last_report_time = now;
    std::ostringstream oss;
    
    for (auto& pair : stats_map) {
        int counter_id = pair.first;
        Stats& s = pair.second;
        
        if (s.jitters.empty()) continue;
        
        // 复制当前抖动数据并排序，用于计算百分位数
        std::vector<long long> sorted_jitters = s.jitters;
        std::sort(sorted_jitters.begin(), sorted_jitters.end());
        
        long long expected_interval = expected_interval_map[counter_id];
        if (expected_interval == 0 && !s.recent_intervals.empty()) {
            expected_interval = calculate_average_interval(s);
        }
        
        // 计算统计指标
        long long max_jitter = sorted_jitters.back(); // 最大值就是最后一个元素
        long long p99_jitter = calculate_percentile(sorted_jitters, 0.999);
        long long p95_jitter = calculate_percentile(sorted_jitters, 0.95);
        long long p70_jitter = calculate_percentile(sorted_jitters, 0.70);

        const long double total_interval_us =
            std::chrono::duration<long double, std::micro>(s.total_interval).count();
        const long double average_interval =
            total_interval_us / static_cast<long double>(s.interval_count);
        const long double average_jitter =
            average_interval - static_cast<long double>(expected_interval);
        std::ostringstream average_value;
        average_value << std::fixed << std::setprecision(1)
                      << average_jitter;
        
        oss << std::left << std::setw(timer_column_width) << counter_id
            << " | " << std::setw(period_column_width) << expected_interval
            << " | " << std::setw(average_column_width) << average_value.str()
            << " | " << std::setw(max_column_width) << max_jitter
            << " | " << std::setw(p99_column_width) << p99_jitter
            << " | " << std::setw(p95_column_width) << p95_jitter
            << " | " << std::setw(p70_column_width) << p70_jitter << '\n';
        
        // 清空当前统计周期的数据，为下一个周期做准备
        s.jitters.clear();
        s.max_jitter = 0;
        s.total_interval = Clock::duration::zero();
        s.interval_count = 0;
    }
    
    const std::string report_rows = oss.str();
    if (report_rows.empty()) return {};
    last_report_rows = report_rows;

    std::string output = report_rows;

    std::ostringstream header;
    header << std::left << std::setw(timer_column_width) << "Timer #"
           << " | " << std::setw(period_column_width) << "Period (us)"
           << " | " << std::setw(average_column_width) << "Avg (us)"
           << " | " << std::setw(max_column_width) << "Max (us)"
           << " | " << std::setw(p99_column_width) << "P99.9 (us)"
           << " | " << std::setw(p95_column_width) << "P95 (us)"
           << " | " << std::setw(p70_column_width) << "P70 (us)\n";
    if (!report_header_printed) {
        output.insert(0, header.str());
        report_header_printed = true;
    }
    
    // 计算并剔除报告本身的耗时
    auto report_end_time = Clock::now();
    long long report_duration = time_diff_us(report_start_time, report_end_time);
    
    // 更新最后报告时间，剔除报告耗时的影响
    common_last_report_time = common_last_report_time + std::chrono::microseconds(report_duration);
    
    return output;
}

void ChronoHelper::print_report(const std::string& output) {
    if (overwrite_output && !last_output.empty()) {
        int line_count = std::count(last_output.begin(), last_output.end(), '\n');
        std::cout << "\033[" << line_count << "A";
    }
    std::cout << output;
    if (overwrite_output) {
        std::cout << std::flush;
        // 保留上一份报告的行数，覆盖刷新时回到正确位置。
        last_output = last_report_rows;
    } else {
        last_output.clear();
    }
}

// 记录时间间隔点并保留原有终端输出行为。
bool ChronoHelper::record(int counter_id, long long expected_interval) {
    const std::string output = record_string(counter_id, expected_interval);
    if (output.empty()) return false;
    print_report(output);
    return true;
}

// 记录时间间隔点并返回报告文本，由调用方决定输出位置。
std::string ChronoHelper::record_string(int counter_id,
                                        long long expected_interval) {
    if (off || counter_id < 0 || counter_id > 10) return {};
    auto now = Clock::now();
    
    if (expected_interval > 0) {
        expected_interval_map[counter_id] = expected_interval;
    }
    
    if (stats_map.find(counter_id) == stats_map.end()) {
        stats_map[counter_id] = Stats();
        stats_map[counter_id].last_call_time = now;
        return {};
    }
    
    Stats& s = stats_map[counter_id];
    long long actual_interval = time_diff_us(s.last_call_time, now);
    
    if (expected_interval == 0) {
        s.recent_intervals.emplace_back(now, actual_interval);
        clean_old_intervals(s, now);
        expected_interval = calculate_average_interval(s);
        expected_interval_map[counter_id] = expected_interval;
    }
    
    s.total_interval += now - s.last_call_time;
    ++s.interval_count;

    // 统计抖动时取绝对值；Avg 列使用实际平均周期减去期望周期，保留正负。
    long long jitter = std::abs(actual_interval - expected_interval);
    
    // 更新统计
    if (jitter > s.max_jitter) s.max_jitter = jitter;
    s.jitters.push_back(jitter);
    s.last_call_time = now;
    
    if (time_diff_us(common_last_report_time, now) >= REPORT_INTERVAL) {
        return report_all(now);
    }
    return {};
}

void ChronoHelper::set_overwrite_output(bool overwrite) {
    overwrite_output = overwrite;
    if (!overwrite) last_output.clear();
}

void ChronoHelper::reset(int counter_id) {
    stats_map.erase(counter_id);
    expected_interval_map.erase(counter_id);
}

void ChronoHelper::set_off(bool v) {
    off = v;
}

}   // namespace Timer
}   // namespace MB_DDF
