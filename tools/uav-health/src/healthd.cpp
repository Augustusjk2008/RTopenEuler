// rk1-uav-healthd: accepts registrations and queries, and looks at the applications and the board at regular times.
// One ordinary thread. No application ever waits for it, except in rk1_health_client_open(), and there with a limit.
#include <array>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <string>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

#include "config.h"
#include "metrics.h"
#include "monitor.h"
#include "transport.h"

namespace rk1::health {
namespace {

constexpr size_t MAX_WAITING = 32;                 // connections that have not said yet what they want
constexpr uint64_t WAITING_LIMIT = 2 * SECOND;
constexpr int ACCEPT_AT_ONCE = 64;                 // then the timer gets its turn, however many keep coming
constexpr uint64_t SYSTEM_INTERVAL = SECOND;

volatile sig_atomic_t stop_requested = 0;
bool journal = false;                              // stderr goes to the journal, which understands "<priority>"

void log_line(int priority, const char *line) {
    if (journal) {
        std::fprintf(stderr, "<%d>%s\n", priority, line);
    } else {
        std::fprintf(stderr, "rk1-uav-healthd: %s\n", line);
    }
}

void log_error(const char *what, int error) {
    char line[300];
    std::snprintf(line, sizeof(line), "%s: %s", what, std::strerror(error));
    log_line(3, line);
}

// The text up to its end, with a '?' for each byte that is no part of a printable UTF-8 character: names go to the
// journal, to terminals and into JSON.
void copy_name(char *target, const char *source, size_t size) {
    const size_t length = strnlen(source, size - 1);
    const auto *text = reinterpret_cast<const unsigned char *>(source);
    size_t at = 0;
    while (at < length) {
        const unsigned char first = text[at];
        const size_t bytes = first < 0x80 ? 1 : first >= 0xC2 && first < 0xE0 ? 2 : (first & 0xF0) == 0xE0 ? 3
                             : first >= 0xF0 && first < 0xF5 ? 4 : 0;
        bool good = bytes != 0 && at + bytes <= length && first >= 0x20 && first != 0x7F;
        for (size_t i = 1; good && i < bytes; ++i) {
            good = (text[at + i] & 0xC0) == 0x80;
        }
        if (good && bytes == 2) {
            good = first != 0xC2 || text[at + 1] >= 0xA0;                                  // control characters
        } else if (good && bytes == 3) {
            good = (first != 0xE0 || text[at + 1] >= 0xA0) && (first != 0xED || text[at + 1] < 0xA0);
        } else if (good && bytes == 4) {
            good = (first != 0xF0 || text[at + 1] >= 0x90) && (first != 0xF4 || text[at + 1] < 0x90);
        }
        if (good) {
            std::memcpy(target + at, text + at, bytes);
            at += bytes;
        } else {
            target[at++] = '?';
        }
    }
    std::memset(target + length, 0, size - length);
}

// When the process started, from /proc/PID/stat (field 22, in clock ticks since boot); 0 = unknown
uint64_t process_start(int32_t pid) {
    char text[1024];
    std::snprintf(text, sizeof(text), "/proc/%d/stat", pid);
    std::FILE *file = std::fopen(text, "re");
    if (file == nullptr) {
        return 0;
    }
    const size_t size = std::fread(text, 1, sizeof(text) - 1, file);
    std::fclose(file);
    text[size] = '\0';
    const char *at = std::strrchr(text, ')');   // end of field 2: a program name may contain spaces and brackets
    for (int field = 2; at != nullptr && field < 22; ++field) {
        at = std::strchr(at + 1, ' ');
    }
    return at == nullptr ? 0 : std::strtoull(at, nullptr, 10) * (SECOND / static_cast<uint64_t>(sysconf(_SC_CLK_TCK)));
}

// Whether stderr is the connection to the journal that systemd names in JOURNAL_STREAM. The variable alone does not say
// so: programs started from a service inherit it.
bool writes_to_journal() {
    const char *stream = std::getenv("JOURNAL_STREAM");
    unsigned long long device = 0;
    unsigned long long inode = 0;
    struct stat info {};
    return stream != nullptr && std::sscanf(stream, "%llu:%llu", &device, &inode) == 2 && fstat(STDERR_FILENO, &info) == 0 &&
           info.st_dev == device && info.st_ino == inode;
}

class Service {
public:
    Service(const Config &config, const std::string &root)
        : config_(config), monitor_(config, monotonic_ns(), log_line), reader_(config, root),
          answer_(RK1_HEALTH_REPORT_MAX) {}

    // listener: a listening SOCK_SEQPACKET socket, not blocking
    int run(int listener);

private:
    // What an epoll event belongs to. The serial number tells a connection from an earlier one in the same place, whose
    // events may still be in the list that is being worked through.
    enum Kind : uint64_t { LISTENER, TIMER, WAITING, REGISTERED };
    static uint64_t tag(Kind kind, size_t index = 0, uint32_t serial = 0) {
        return static_cast<uint64_t>(kind) << 48 | static_cast<uint64_t>(index) << 32 | serial;
    }
    struct Connection {
        int fd = -1;
        uint32_t serial = 0;
        uint64_t since = 0;
        const rk1_health_block *block = nullptr;   // only when registered

        bool unregistered() const { return __atomic_load_n(&block->closed, __ATOMIC_ACQUIRE) != 0; }
    };

    bool watch(int operation, int fd, uint32_t events, uint64_t data) {
        struct epoll_event event {};
        event.events = events;
        event.data.u64 = data;
        return epoll_ctl(epoll_, operation, fd, &event) == 0;
    }
    void listen_again(bool yes) {
        if (listening_ != yes && watch(EPOLL_CTL_MOD, listener_, yes ? static_cast<uint32_t>(EPOLLIN) : 0U, tag(LISTENER))) {
            listening_ = yes;
        }
    }

    void accept_connections();
    void first_message(Connection &waiting);
    int register_app(Connection &waiting, const rk1_health_register &request, int memfd);
    void answer(int fd, int status, uint32_t slot);
    void drop(Connection &waiting);
    void end_registration(size_t slot);
    void notice_ends();
    uint64_t look();
    void tick();

    Config config_;
    Monitor monitor_;
    SystemReader reader_;
    int listener_ = -1;
    int epoll_ = -1;
    int timer_ = -1;
    bool listening_ = true;
    uint32_t serial_ = 0;
    uint64_t next_system_ = 0;
    std::array<Connection, MAX_WAITING> waiting_;
    std::array<Connection, RK1_HEALTH_MAX_APPS> registered_;
    std::vector<uint8_t> answer_;
};

int Service::run(int listener) {
    listener_ = listener;
    epoll_ = epoll_create1(EPOLL_CLOEXEC);
    timer_ = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    struct itimerspec schedule {};
    // A beat can occur just after a look, and its deadline can expire just after another one.
    // Split the configured detection allowance over both edges. At most 500 ms per half.
    schedule.it_interval.tv_nsec = static_cast<long>(config_.sample_interval_ms) * 500000L;
    schedule.it_value = schedule.it_interval;
    if (epoll_ < 0 || timer_ < 0 || timerfd_settime(timer_, 0, &schedule, nullptr) != 0 ||
        !watch(EPOLL_CTL_ADD, listener_, EPOLLIN, tag(LISTENER)) || !watch(EPOLL_CTL_ADD, timer_, EPOLLIN, tag(TIMER))) {
        log_error("cannot set up the event loop", errno);
        return 1;
    }
    tick();
    std::array<struct epoll_event, 32> events {};
    while (stop_requested == 0) {
        const int count = epoll_wait(epoll_, events.data(), static_cast<int>(events.size()), -1);
        if (count < 0 && errno != EINTR) {
            log_error("epoll_wait", errno);
            return 1;
        }
        for (int i = 0; i < count; ++i) {
            const uint64_t data = events[static_cast<size_t>(i)].data.u64;
            const size_t index = data >> 32 & 0xFFFF;
            const auto serial = static_cast<uint32_t>(data);
            switch (static_cast<Kind>(data >> 48)) {
            case LISTENER:
                accept_connections();
                break;
            case TIMER: {
                uint64_t expirations = 0;   // how many does not matter: only times count
                if (read(timer_, &expirations, sizeof(expirations)) > 0) {
                    tick();
                }
                break;
            }
            case WAITING:
                if (waiting_[index].fd >= 0 && waiting_[index].serial == serial) {
                    first_message(waiting_[index]);
                }
                break;
            case REGISTERED:
                if (registered_[index].fd >= 0 && registered_[index].serial == serial) {
                    end_registration(index);
                }
                break;
            }
        }
    }
    // The applications notice the end of their connections and register with the next instance. That is no fault of
    // theirs, so nothing is reported.
    return 0;
}

void Service::accept_connections() {
    for (int i = 0; i < ACCEPT_AT_ONCE; ++i) {
        Connection *place = nullptr;
        for (Connection &connection : waiting_) {
            if (connection.fd < 0) {
                place = &connection;
                break;
            }
        }
        if (place == nullptr) {
            listen_again(false);   // until the next tick; the others keep waiting in the queue of the listening socket
            return;
        }
        const int fd = accept4(listener_, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
        if (fd < 0) {
            if (errno == EINTR || errno == ECONNABORTED) {
                continue;
            }
            if (errno != EAGAIN) {
                // For example no descriptors left. The queue stays readable, so asking at once would be a busy loop.
                log_error("accept", errno);
                listen_again(false);
            }
            return;
        }
        place->fd = fd;
        place->serial = ++serial_;
        place->since = monotonic_ns();
        if (!watch(EPOLL_CTL_ADD, fd, EPOLLIN, tag(WAITING, static_cast<size_t>(place - waiting_.data()), place->serial))) {
            drop(*place);
            continue;
        }
        first_message(*place);   // it has usually arrived already
    }
}

void Service::drop(Connection &waiting) {
    close(waiting.fd);
    waiting = Connection {};
}

void Service::answer(int fd, int status, uint32_t slot) {
    rk1_health_reply reply {};
    fill_header(reply.header, RK1_HEALTH_MESSAGE_REPLY, sizeof(reply));
    reply.status = status;
    reply.slot = slot;
    send_message(fd, &reply, sizeof(reply));   // when it fails the peer has gone, and its end is reported by epoll
}

void Service::first_message(Connection &waiting) {
    rk1_health_register request {};            // the longest message anybody may send
    int memfd = -1;
    const int size = receive_message(waiting.fd, &request, sizeof(request), &memfd);
    if (size == -EAGAIN) {
        return;                                // tick() ends the wait
    }
    const rk1_health_header &header = request.header;
    bool registered = false;
    if (size >= static_cast<int>(sizeof(header)) && header.magic == RK1_HEALTH_MAGIC) {
        if (header.version != RK1_HEALTH_PROTOCOL_VERSION) {
            answer(waiting.fd, -EPROTO, 0);
        } else if (header.type == RK1_HEALTH_MESSAGE_QUERY && size == static_cast<int>(sizeof(header))) {
            const uint64_t now = look();
            send_message(waiting.fd, answer_.data(), monitor_.report(now, answer_.data()));
        } else if (header.type == RK1_HEALTH_MESSAGE_REGISTER && size == static_cast<int>(sizeof(request))) {
            const int status = register_app(waiting, request, memfd);
            registered = status == 0;
            if (!registered) {
                answer(waiting.fd, status, 0);
            }
        }
    }
    if (memfd >= 0) {
        close(memfd);                          // the mapping stays
    }
    if (registered) {
        waiting = Connection {};               // its descriptor now belongs to registered_
    } else {
        drop(waiting);
    }
}

int Service::register_app(Connection &waiting, const rk1_health_register &request, int memfd) {
    if (request.heartbeat_period_ms < 1 || request.heartbeat_period_ms > 60000 || request.allowed_missed_heartbeats < 1 ||
        request.allowed_missed_heartbeats > 100 || request.startup_timeout_ms < 100 ||
        request.startup_timeout_ms > 3600000 || request.progress_timeout_ms > 3600000 || request.app_name[0] == '\0' ||
        memfd < 0) {
        return -EINVAL;
    }
    struct ucred peer {};                      // from the kernel: who called connect()
    socklen_t length = sizeof(peer);
    if (getsockopt(waiting.fd, SOL_SOCKET, SO_PEERCRED, &peer, &length) != 0) {
        return -errno;
    }
    AppInfo info;
    copy_name(info.name, request.app_name, sizeof(info.name));
    copy_name(info.version, request.app_version, sizeof(info.version));
    info.pid = peer.pid;
    info.uid = peer.uid;
    info.process_started_ns = process_start(peer.pid);
    info.heartbeat_period_ms = request.heartbeat_period_ms;
    info.allowed_missed_heartbeats = request.allowed_missed_heartbeats;
    info.startup_timeout_ms = request.startup_timeout_ms;
    info.progress_timeout_ms = request.progress_timeout_ms;

    const rk1_health_block *block = nullptr;
    const int error = map_block(memfd, block);
    if (error != 0) {
        return error;
    }
    notice_ends();
    const int slot = monitor_.add(info, block, monotonic_ns());
    if (slot < 0) {
        munmap(const_cast<rk1_health_block *>(block), sizeof(*block));
        return slot;
    }
    Connection &registration = registered_[static_cast<size_t>(slot)];
    registration = waiting;
    registration.serial = ++serial_;
    registration.block = block;
    // From now on only the end of the connection matters, which epoll always reports. Asking for nothing else means
    // that an application cannot keep the service busy by sending.
    if (!watch(EPOLL_CTL_MOD, registration.fd, 0, tag(REGISTERED, static_cast<size_t>(slot), registration.serial))) {
        log_error("epoll_ctl", errno);
    }
    answer(registration.fd, 0, static_cast<uint32_t>(slot));
    return 0;
}

void Service::end_registration(size_t slot) {
    Connection &registration = registered_[slot];
    monitor_.remove(static_cast<int>(slot), registration.unregistered(), monotonic_ns());
    munmap(const_cast<rk1_health_block *>(registration.block), sizeof(*registration.block));
    close(registration.fd);
    registration = Connection {};
}

// Ends the registrations of the applications that are gone. epoll reports the end of a connection at once, but in any
// order with the timer and new connections. After a time in which the service was held up, an application that crashed and
// was started again would be registered before its crash is noticed, and the fault would stay; an orderly end would look
// like missing heartbeats; a place that is free would look taken. So this comes before every look and every registration.
void Service::notice_ends() {
    std::array<struct pollfd, RK1_HEALTH_MAX_APPS> peers {};
    for (size_t slot = 0; slot < peers.size(); ++slot) {
        peers[slot].fd = registered_[slot].fd;   // poll() passes over -1; without a request it reports only the end
    }
    poll(peers.data(), peers.size(), 0);         // should it fail, epoll still reports every end
    for (size_t slot = 0; slot < peers.size(); ++slot) {
        // An application that has unregistered is gone, even while a child made with fork() holds its connection.
        if (peers[slot].revents != 0 || (peers[slot].fd >= 0 && registered_[slot].unregistered())) {
            end_registration(slot);
        }
    }
}

// Looks at all applications and returns the time after it.
uint64_t Service::look() {
    notice_ends();
    const uint64_t before = monotonic_ns();
    monitor_.read();
    const uint64_t after = monotonic_ns();
    monitor_.judge(before, after);
    return after;
}

void Service::tick() {
    const uint64_t now = look();
    if (now >= next_system_) {
        next_system_ = now + SYSTEM_INTERVAL - MILLISECOND * config_.sample_interval_ms / 4;   // on the nearest tick
        monitor_.system(reader_.read(), now);
    }
    for (Connection &connection : waiting_) {
        if (connection.fd >= 0 && now - connection.since > WAITING_LIMIT) {
            drop(connection);
        }
    }
    listen_again(true);
}

// ---- start ----------------------------------------------------------------------------------------------------------

// The socket that systemd has opened (rk1-uav-health.socket); -1 = started in another way, -2 = not usable.
// systemd keeps it while the service restarts: applications can always connect and are served by the next instance.
int listener_from_systemd() {
    const char *pid = std::getenv("LISTEN_PID");
    const char *count = std::getenv("LISTEN_FDS");
    if (pid == nullptr || count == nullptr || std::atoi(pid) != getpid()) {
        return -1;
    }
    constexpr int fd = 3;
    const auto option = [](int name) {
        int value = -1;
        socklen_t length = sizeof(value);
        return getsockopt(fd, SOL_SOCKET, name, &value, &length) == 0 ? value : -1;
    };
    if (std::atoi(count) != 1 || option(SO_DOMAIN) != AF_UNIX || option(SO_TYPE) != SOCK_SEQPACKET ||
        option(SO_ACCEPTCONN) != 1) {
        log_line(3, "systemd must pass one listening SOCK_SEQPACKET socket (rk1-uav-health.socket)");
        return -2;
    }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    return fd;
}

// Without systemd: for tests and for a start by hand
int open_listener(const std::string &path) {
    const int probe = connect_to(path.c_str());
    if (probe >= 0 || probe == -EAGAIN) {
        if (probe >= 0) {
            close(probe);
        }
        log_line(3, ("another instance is already serving " + path).c_str());
        return -1;
    }
    struct stat info {};
    if (probe == -ECONNREFUSED && lstat(path.c_str(), &info) == 0 && S_ISSOCK(info.st_mode)) {
        unlink(path.c_str());   // left behind by an instance that was killed
    }
    const size_t slash = path.rfind('/');
    const std::string folder = slash == std::string::npos ? "" : path.substr(0, slash);
    if (!folder.empty() && mkdir(folder.c_str(), 0755) != 0 && errno != EEXIST) {
        log_error(folder.c_str(), errno);
        return -1;
    }
    struct sockaddr_un address {};
    address.sun_family = AF_UNIX;
    if (path.size() >= sizeof(address.sun_path)) {
        log_error(path.c_str(), ENAMETOOLONG);
        return -1;
    }
    std::strcpy(address.sun_path, path.c_str());
    const int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0 || bind(fd, reinterpret_cast<const struct sockaddr *>(&address), sizeof(address)) != 0 ||
        chmod(path.c_str(), 0666) != 0 || listen(fd, SOMAXCONN) != 0) {
        log_error(path.c_str(), errno);
        if (fd >= 0) {
            close(fd);
        }
        return -1;
    }
    return fd;
}

void print_usage(std::FILE *to) {
    std::fputs("usage: rk1-uav-healthd [--config FILE] [--socket PATH]\n"
               "       rk1-uav-healthd --check-config FILE\n"
               "  --config FILE        settings (the service uses /etc/rk1/uav-health.conf)\n"
               "  --check-config FILE  show the settings that FILE gives; exit status 1 when it has mistakes\n"
               "  --socket PATH        listen here when systemd passes no socket (default " RK1_HEALTH_DEFAULT_SOCKET ")\n"
               "  --root DIR           read DIR/proc, DIR/sys and the data partition below DIR (tests)\n"
               "  --version\n", to);
}

int check_config(const std::string &path) {
    Config config;
    std::vector<std::string> problems;
    load_config(path, config, problems);
    std::printf("sample_interval_ms=%u\ntemperature_limit_c=%u\ndata_path=%s\ndata_min_free_mib=%u\nlinks=",
                config.sample_interval_ms, config.temperature_limit_c, config.data_path.c_str(), config.data_min_free_mib);
    for (size_t i = 0; i < config.links.size(); ++i) {
        std::printf("%s%s", i == 0 ? "" : ",", config.links[i].c_str());
    }
    std::printf("\n");
    for (const std::string &problem : problems) {
        std::fprintf(stderr, "%s\n", problem.c_str());
    }
    return problems.empty() ? 0 : 1;
}

int start(int argc, char **argv) {
    std::string config_path;
    std::string socket_path = socket_path_or_default(nullptr);
    std::string root;
    for (int i = 1; i < argc; ++i) {
        const std::string option = argv[i];
        const char *value = i + 1 < argc ? argv[i + 1] : nullptr;
        if (option == "--help" || option == "-h") {
            print_usage(stdout);
            return 0;
        }
        if (option == "--version") {
            std::printf("rk1-uav-healthd %s, protocol %u\n", RK1_UAV_HEALTH_VERSION, RK1_HEALTH_PROTOCOL_VERSION);
            return 0;
        }
        if (value == nullptr) {
            print_usage(stderr);
            return 2;
        }
        ++i;
        if (option == "--check-config") {
            return check_config(value);
        }
        if (option == "--config") {
            config_path = value;
        } else if (option == "--socket") {
            socket_path = value;
        } else if (option == "--root") {
            root = value;
        } else {
            print_usage(stderr);
            return 2;
        }
    }
    journal = writes_to_journal();
    Config config;
    std::vector<std::string> problems;
    if (!config_path.empty()) {
        load_config(config_path, config, problems);
    }
    for (const std::string &problem : problems) {
        log_line(4, (problem + " (ignored)").c_str());   // a mistake in the file must not stop the watching
    }

    struct sigaction action {};
    action.sa_handler = [](int) { stop_requested = 1; };
    sigaction(SIGTERM, &action, nullptr);
    sigaction(SIGINT, &action, nullptr);

    int listener = listener_from_systemd();
    const bool own = listener == -1;
    if (own) {
        listener = open_listener(socket_path);
    }
    if (listener < 0) {
        return 1;
    }
    char line[200];
    std::snprintf(line, sizeof(line), "version %s: two looks per %u ms, temperature limit %u C, data partition %s, %zu links",
                  RK1_UAV_HEALTH_VERSION, config.sample_interval_ms, config.temperature_limit_c,
                  config.data_path.empty() ? "not watched" : config.data_path.c_str(), config.links.size());
    log_line(6, line);
    const int status = Service(config, root).run(listener);
    if (own) {
        unlink(socket_path.c_str());
    }
    return status;
}

}  // namespace
}  // namespace rk1::health

int main(int argc, char **argv) {
    return rk1::health::start(argc, argv);
}
