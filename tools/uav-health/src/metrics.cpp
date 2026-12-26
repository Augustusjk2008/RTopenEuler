#include "metrics.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace rk1::health {
namespace {

// The start of a small file as text; empty when it cannot be read
std::string read_text(const std::string &path) {
    char buffer[4096];
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return "";
    }
    const ssize_t size = ::read(fd, buffer, sizeof(buffer));
    close(fd);
    return size > 0 ? std::string(buffer, static_cast<size_t>(size)) : "";
}

bool read_integer(const std::string &path, long long &value) {
    const std::string text = read_text(path);
    char *end = nullptr;
    value = std::strtoll(text.c_str(), &end, 10);
    return end != text.c_str();
}

}  // namespace

SystemReader::SystemReader(const Config &config, std::string root) : config_(config), root_(std::move(root)) {}

SystemState SystemReader::read() {
    SystemState state;
    read_cpu(state);
    read_memory(state);
    read_temperature(state);
    read_data(state);
    for (const std::string &name : config_.links) {
        state.links.push_back(read_link(name));
    }
    return state;
}

// Load since the call before, over all CPUs
void SystemReader::read_cpu(SystemState &state) {
    const std::string text = read_text(root_ + "/proc/stat");
    unsigned long long user = 0, nice = 0, system = 0, idle = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
    if (std::sscanf(text.c_str(), "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &user, &nice, &system, &idle, &iowait,
                    &irq, &softirq, &steal) != 8) {
        return;
    }
    const uint64_t all = user + nice + system + idle + iowait + irq + softirq + steal;
    const uint64_t unused = idle + iowait;
    if (cpu_total_ != 0 && all > cpu_total_ && unused >= cpu_idle_) {   // iowait may run backwards
        const uint64_t passed = all - cpu_total_;
        const uint64_t rested = std::min<uint64_t>(unused - cpu_idle_, passed);
        state.cpu_permille = static_cast<uint32_t>((passed - rested) * 1000 / passed);
    }
    cpu_total_ = all;
    cpu_idle_ = unused;
}

void SystemReader::read_memory(SystemState &state) const {
    const std::string text = read_text(root_ + "/proc/meminfo");
    const auto kib = [&text](const char *key) -> uint64_t {
        const size_t at = text.find(key);
        return at == std::string::npos ? 0 : std::strtoull(text.c_str() + at + std::strlen(key), nullptr, 10);
    };
    const uint64_t total = kib("MemTotal:");
    const uint64_t available = std::min(kib("MemAvailable:"), total);
    if (total != 0) {
        state.memory_used_permille = static_cast<uint32_t>((total - available) * 1000 / total);
    }
}

// The hottest sensor. Temperatures may be below zero; a sensor that cannot be read does not count.
void SystemReader::read_temperature(SystemState &state) const {
    const std::string folder = root_ + "/sys/class/thermal";
    DIR *directory = opendir(folder.c_str());
    if (directory == nullptr) {
        return;
    }
    while (const struct dirent *entry = readdir(directory)) {
        long long value = 0;
        if (std::strncmp(entry->d_name, "thermal_zone", 12) == 0 &&
            read_integer(folder + "/" + entry->d_name + "/temp", value) && value > -200000 && value < 1000000) {
            state.temperature_millicelsius = std::max(state.temperature_millicelsius, static_cast<int32_t>(value));
        }
    }
    closedir(directory);
}

// The folder exists on the root file system even when nothing is mounted there, and the free space there must not be
// taken for that of the data partition. A mount point is on another device than the folder above it, or is "/" itself.
void SystemReader::read_data(SystemState &state) const {
    if (config_.data_path.empty()) {
        return;
    }
    const std::string path = root_ + config_.data_path;
    struct stat here {};
    struct stat above {};
    struct statvfs space {};
    if (stat(path.c_str(), &here) != 0 || stat((path + "/..").c_str(), &above) != 0 ||
        (here.st_dev == above.st_dev && here.st_ino != above.st_ino) || statvfs(path.c_str(), &space) != 0) {
        state.data_state = RK1_HEALTH_DATA_NOT_MOUNTED;
        return;
    }
    // ext4 turns read-only when it meets an error on the eMMC.
    state.data_state = (space.f_flag & ST_RDONLY) != 0 ? RK1_HEALTH_DATA_READ_ONLY : RK1_HEALTH_DATA_OK;
    state.data_free_bytes = static_cast<uint64_t>(space.f_bavail) * space.f_frsize;
    state.data_total_bytes = static_cast<uint64_t>(space.f_blocks) * space.f_frsize;
}

// carrier cannot be read while an interface is switched off, and a missing interface has no files at all: both are
// "not connected". A CAN interface loses its carrier when it goes bus-off.
LinkState SystemReader::read_link(const std::string &name) const {
    const std::string folder = root_ + "/sys/class/net/" + name;
    LinkState link;
    long long value = 0;
    link.up = read_integer(folder + "/carrier", value) && value == 1;
    if (read_integer(folder + "/carrier_down_count", value)) {
        link.down_count = static_cast<uint64_t>(value);
    }
    return link;
}

}  // namespace rk1::health
