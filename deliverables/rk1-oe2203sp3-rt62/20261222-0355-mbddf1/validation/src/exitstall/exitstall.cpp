// The program returns from main() while its terminal is stuck (a full pipe that nobody reads, as after Ctrl+S).
//   exitstall MODE [SECONDS]   what happened just before the return:
//     normal    an ordinary thread is stuck in its own LOG_WARN (public API only, so this also builds with 1.1.0: -DOLD)
//     queued    a line of a real-time thread is in the queue (the output thread is stuck in write())
//     nodds     as queued, without DDSCore: only Logger::start_output_thread()
//     quiet     nothing was logged after the terminal got stuck
// After SECONDS (10) the terminal is read again.
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/Debug/Logger.h"
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <time.h>
#include <unistd.h>
#include <vector>

static double now() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return static_cast<double>(t.tv_sec) + static_cast<double>(t.tv_nsec) / 1e9;
}

static int child(const std::string& mode, int out) {
    dup2(out, 1);
    dup2(out, 2);
#ifndef OLD
    if (mode == "nodds") MB_DDF::Debug::Logger::instance().start_output_thread();
    else
#endif
    MB_DDF::DDS::DDSCore::instance().initialize();
    const int flags = fcntl(out, F_GETFL);
    fcntl(out, F_SETFL, flags | O_NONBLOCK);
    const std::vector<char> junk(4096, 'x');
    while (write(out, junk.data(), junk.size()) > 0) {}
    while (write(out, "x", 1) > 0) {}
    fcntl(out, F_SETFL, flags);
    if (mode == "normal") std::thread([] { LOG_WARN << "stuck"; }).detach();
#ifndef OLD
    else if (mode != "quiet") MB_DDF::Debug::Detail::queue_log(MB_DDF::Debug::LogLevel::WARN, "queued", 6, 1, "f");
#endif
    usleep(100000);
    return 0;
}

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "queued";
    const double limit = argc > 2 ? atof(argv[2]) : 10;
    int fd[2];
    if (pipe(fd)) return 1;
    const pid_t p = fork();
    if (p == 0) return child(mode, fd[1]);
    fcntl(fd[0], F_SETFL, O_NONBLOCK);
    const double start = now();
    double read_again = 0;
    int status = 0;
    while (waitpid(p, &status, WNOHANG) == 0) {
        if (read_again == 0 && now() - start > limit) read_again = now();
        if (read_again != 0) {
            char buffer[4096];
            while (read(fd[0], buffer, sizeof buffer) > 0) {}
            if (now() - read_again > 5) kill(p, SIGKILL);
        }
        usleep(10000);
    }
    const std::string end = WIFEXITED(status) ? "exit code " + std::to_string(WEXITSTATUS(status)) : "signal " + std::to_string(WTERMSIG(status));
    if (read_again == 0) printf("%-7s ended after %.1f s, %s\n", mode.c_str(), now() - start, end.c_str());
    else printf("%-7s still running after %.0f s; the terminal is read again: ended %.1f s later, %s\n", mode.c_str(), limit, now() - read_again, end.c_str());
    return status == 0 ? 0 : 1;
}
