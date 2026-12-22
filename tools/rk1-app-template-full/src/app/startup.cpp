#include "app/startup.h"

#include "MB_DDF/Debug/Logger.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <semaphore.h>
#include <string>
#include <sys/file.h>
#include <sys/mman.h>
#include <unistd.h>

namespace app {
namespace {

// 与 MB_DDF 用同样的规则确定共享内存的名字
std::string segment_name() {
    const char* name = std::getenv("MB_DDF_SHM_NAME");
    return name != nullptr && name[0] == '/' && name[1] != '\0' && std::strchr(name + 1, '/') == nullptr ? name : "/MB_DDF_V2_SHM";
}

// 映射着 path 的其他进程（"进程号 名字"，逗号分隔）。看不到某些进程的内存映射时（不是 root）complete 为 false
std::string users_of(const std::string& path, bool& complete) {
    std::string users;
    complete = true;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator("/proc", error)) {
        const std::string pid = entry.path().filename();
        if (!std::isdigit(static_cast<unsigned char>(pid[0])) || pid == std::to_string(getpid())) continue;
        std::ifstream maps(entry.path() / "maps");
        if (!maps.is_open() && std::filesystem::exists(entry.path(), error)) complete = false;
        bool uses = false;
        for (std::string line; !uses && std::getline(maps, line);) {
            uses = line.size() > path.size() && line.compare(line.size() - path.size(), path.size(), path) == 0;
        }
        if (!uses) continue;
        std::string name;
        std::getline(std::ifstream(entry.path() / "comm"), name);
        users += (users.empty() ? "" : ", ") + pid + " " + name;
    }
    return users;
}

}  // namespace

std::string beside_program(const std::string& name) {
    std::error_code error;
    const auto program = std::filesystem::read_symlink("/proc/self/exe", error);
    return error ? name : (program.parent_path() / name).string();
}

bool only_instance() {
    static const std::string path = "/tmp/" + std::string(program_invocation_short_name) + ".lock";
    const int fd = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0666);  // 一直开着，进程结束时自动解锁
    if (fd < 0) return true;
    for (int i = 0; i < 50; ++i) {
        if (flock(fd, LOCK_EX | LOCK_NB) == 0) return true;
        usleep(100'000);
    }
    LOG_ERROR << program_invocation_short_name << " is already running on this board";
    return false;
}

void remove_unused_segment() {
    const std::string name = segment_name();
    const std::string path = "/dev/shm" + name;
    if (access(path.c_str(), F_OK) != 0) return;

    // MB_DDF 创建、打开共享内存时持有这把文件锁。拿着它检查和删除，就不会撞上正在启动的进程
    std::string lock_name = name;
    std::replace(lock_name.begin(), lock_name.end(), '/', '_');
    const int lock = open(("/tmp/" + lock_name + ".init.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0666);
    if (lock < 0) return;
    while (flock(lock, LOCK_EX) != 0 && errno == EINTR) {
    }
    bool complete = false;
    const std::string users = users_of(path, complete);
    if (!users.empty()) {
        LOG_INFO << "shared memory " << path << " is kept, in use by: " << users;
    } else if (!complete) {
        LOG_WARN << "shared memory " << path << " is kept: only root can see whether another program uses it";
    } else if (shm_unlink(name.c_str()) == 0) {
        sem_unlink((name + "_sem").c_str());
        LOG_INFO << "removed shared memory " << path << " left by an earlier run";
    }
    close(lock);
}

}  // namespace app
