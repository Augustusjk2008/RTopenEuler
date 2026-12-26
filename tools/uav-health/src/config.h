// The settings of the service: /etc/rk1/uav-health.conf
#ifndef RK1_UAV_HEALTH_CONFIG_H
#define RK1_UAV_HEALTH_CONFIG_H

#include <cstdint>
#include <string>
#include <vector>

namespace rk1::health {

struct Config {
    uint32_t sample_interval_ms = 250;
    uint32_t temperature_limit_c = 85;    // 0: not watched
    std::string data_path = "/data";      // empty: not watched
    uint32_t data_min_free_mib = 1024;    // 0: free space not watched
    std::vector<std::string> links;       // interfaces that must stay connected
};

// Reads the file over the values in config. Lines that are wrong are described in problems and change nothing.
void load_config(const std::string &path, Config &config, std::vector<std::string> &problems);

}  // namespace rk1::health

#endif
