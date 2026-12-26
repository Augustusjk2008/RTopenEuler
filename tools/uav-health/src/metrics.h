// Reads the state of the board from /proc, /sys and the data partition
#ifndef RK1_UAV_HEALTH_METRICS_H
#define RK1_UAV_HEALTH_METRICS_H

#include <cstdint>
#include <string>
#include <vector>

#include "config.h"
#include "rk1/uav_health_protocol.h"

namespace rk1::health {

struct LinkState {
    bool up = false;
    uint64_t down_count = 0;   // how often the kernel has seen this link go down
};

struct SystemState {
    uint32_t cpu_permille = 0;
    uint32_t memory_used_permille = 0;
    int32_t temperature_millicelsius = RK1_HEALTH_NO_TEMPERATURE;
    uint32_t data_state = RK1_HEALTH_DATA_NOT_WATCHED;
    uint64_t data_free_bytes = 0;
    uint64_t data_total_bytes = 0;
    std::vector<LinkState> links;   // one for each configured link
};

class SystemReader {
public:
    // root: in front of every path; empty except in the tests
    SystemReader(const Config &config, std::string root);
    SystemState read();

private:
    void read_cpu(SystemState &state);
    void read_memory(SystemState &state) const;
    void read_temperature(SystemState &state) const;
    void read_data(SystemState &state) const;
    LinkState read_link(const std::string &name) const;

    Config config_;
    std::string root_;
    uint64_t cpu_total_ = 0;
    uint64_t cpu_idle_ = 0;
};

}  // namespace rk1::health

#endif
