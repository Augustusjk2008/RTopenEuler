// Tests of the client library. The test plays the service itself, so that it can be slow, silent or wrong on purpose.
// health_client_test [NAME]: runs all tests, or one.
#include "check.h"

#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <fstream>
#include <functional>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <pthread.h>
#include <sched.h>
#include <string>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "rk1/uav_health.h"
#include "transport.h"

using namespace rk1::health;

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr bool SANITIZED = true;
#else
constexpr bool SANITIZED = false;

// Counts what the library allocates and locks: calls from a shared library find these definitions first.
std::atomic<long> allocations {0};
std::atomic<long> locks {0};
thread_local bool refuse_helper = false;
extern "C" int pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*start)(void *), void *arg) {
    if (refuse_helper) {
        return EAGAIN;
    }
    static auto create = reinterpret_cast<decltype(&pthread_create)>(dlsym(RTLD_NEXT, "pthread_create"));
    return create(thread, attributes, start, arg);
}
int (*real_lock)(pthread_mutex_t *) = nullptr;
extern "C" void *__libc_malloc(size_t size);
extern "C" void *malloc(size_t size) {
    ++allocations;
    return __libc_malloc(size);
}
extern "C" int pthread_mutex_lock(pthread_mutex_t *mutex) {
    ++locks;
    if (real_lock == nullptr) {
        real_lock = reinterpret_cast<int (*)(pthread_mutex_t *)>(dlsym(RTLD_NEXT, "pthread_mutex_lock"));
    }
    return real_lock(mutex);
}
#endif

namespace {

std::string scratch;   // a folder for the sockets

int64_t now_ms() {
    return static_cast<int64_t>(monotonic_ns() / 1000000U);
}

bool within(int64_t limit_ms, const std::function<bool()> &condition) {
    for (const int64_t end = now_ms() + limit_ms; !condition();) {
        if (now_ms() > end) {
            return false;
        }
        usleep(2000);
    }
    return true;
}

int entries(const char *folder) {
    int count = 0;
    DIR *directory = opendir(folder);
    while (directory != nullptr && readdir(directory) != nullptr) {
        ++count;
    }
    closedir(directory);
    return count;
}

int threads() {
    return entries("/proc/self/task");
}

// A thread that has been joined stays listed for a moment.
bool threads_become(int number) {
    return within(500, [number] { return threads() == number; });
}

struct Registration {
    int fd = -1;
    int seals = 0;
    rk1_health_register request {};
    const rk1_health_block *block = nullptr;

    uint64_t heartbeats() const { return __atomic_load_n(&block->heartbeats, __ATOMIC_RELAXED); }
    bool closed() const { return __atomic_load_n(&block->closed, __ATOMIC_ACQUIRE) != 0; }
    // Whether the application ends the connection within this time
    bool ended(int64_t timeout_ms) const {
        char byte;
        return wait_readable(fd, -1, timeout_ms) == Wait::Readable && recv(fd, &byte, 1, MSG_DONTWAIT) == 0;
    }
    void drop() {
        if (fd >= 0) {
            close(fd);
            fd = -1;
        }
        if (block != nullptr) {
            munmap(const_cast<rk1_health_block *>(block), sizeof(*block));
            block = nullptr;
        }
    }
    ~Registration() { drop(); }
};

class FakeService {
public:
    explicit FakeService(const std::string &name, int backlog = 64) : path(scratch + "/" + name) {
        struct sockaddr_un address {};
        address.sun_family = AF_UNIX;
        std::strcpy(address.sun_path, path.c_str());
        listener = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        CHECK(bind(listener, reinterpret_cast<const struct sockaddr *>(&address), sizeof(address)) == 0);
        CHECK(listen(listener, backlog) == 0);
    }
    ~FakeService() {
        close(listener);
        unlink(path.c_str());
    }
    int accept_one(int64_t timeout_ms) const {
        return wait_readable(listener, -1, timeout_ms) == Wait::Readable
                   ? accept4(listener, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK) : -1;
    }
    // Takes the next registration, without an answer
    bool take(Registration &registration, int64_t timeout_ms = 3000) const {
        registration.drop();
        registration.fd = accept_one(timeout_ms);
        if (registration.fd < 0) {
            return false;
        }
        int memfd = -1;
        wait_readable(registration.fd, -1, 1000);
        const int size = receive_message(registration.fd, &registration.request, sizeof(registration.request), &memfd);
        CHECK_IS(size, sizeof(registration.request));
        registration.seals = fcntl(memfd, F_GET_SEALS);
        CHECK_IS(map_block(memfd, registration.block), 0);
        close(memfd);
        return registration.block != nullptr;
    }
    static void answer(const Registration &registration, int status, uint16_t version = RK1_HEALTH_PROTOCOL_VERSION) {
        rk1_health_reply reply {};
        fill_header(reply.header, RK1_HEALTH_MESSAGE_REPLY, sizeof(reply));
        reply.header.version = version;
        reply.status = status;
        CHECK_IS(send_message(registration.fd, &reply, sizeof(reply)), 0);
    }

    std::string path;
    int listener;
};

rk1_health_client_options_t options_for(const std::string &path, uint32_t open_timeout_ms = 1000) {
    rk1_health_client_options_t options;
    rk1_health_client_options_init(&options);
    std::snprintf(options.socket_path, sizeof(options.socket_path), "%s", path.c_str());
    options.open_timeout_ms = open_timeout_ms;
    return options;
}

// Opens a handle against a service that answers at once
rk1_health_client_t *open_registered(const FakeService &service, Registration &registration,
                                     const rk1_health_client_options_t &options) {
    std::thread other([&] {
        if (service.take(registration)) {
            FakeService::answer(registration, 0);
        }
    });
    rk1_health_client_t *client = rk1_health_client_open(&options);
    other.join();
    CHECK_IS(rk1_health_client_status(client), 0);
    return client;
}

// Runs work in a child process.
pid_t start_child(const std::function<void()> &work) {
    std::fflush(stdout);
    const pid_t child = fork();
    if (child < 0) {
        std::perror("fork");
        std::exit(1);
    }
    if (child == 0) {
        prctl(PR_SET_DUMPABLE, 0);   // no crash reports of processes that are meant to crash
        failures = 0;
        work();
        std::fflush(stdout);
        _exit(failures > 100 ? 100 : failures);
    }
    return child;
}

// The number of checks that failed in the child, or the signal that ended it as a negative number
int result_of(pid_t child) {
    int status = 0;
    if (waitpid(child, &status, 0) != child) {
        return -1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
}

int in_child(const std::function<void()> &work) {
    return result_of(start_child(work));
}

// ---------------------------------------------------------------------------------------------------------------------

void test_options() {
    rk1_health_client_options_t options;
    std::memset(&options, 0xFF, sizeof(options));
    rk1_health_client_options_init(&options);
    CHECK_IS(options.structure_size, sizeof(options));
    CHECK_IS(options.heartbeat_period_ms, 250);
    CHECK_IS(options.allowed_missed_heartbeats, 2);
    CHECK_IS(options.startup_timeout_ms, 30000);
    CHECK_IS(options.progress_timeout_ms, 0);
    CHECK_IS(options.open_timeout_ms, 500);
    CHECK(std::strcmp(options.app_name, "health_client_test") == 0);
    CHECK(options.app_version[0] == '\0' && options.socket_path[0] == '\0');
    rk1_health_client_options_init(nullptr);
}

void test_null_handle() {
    CHECK_IS(rk1_health_heartbeat(nullptr), -EINVAL);
    CHECK_IS(rk1_health_set_progress(nullptr, 1), -EINVAL);
    CHECK_IS(rk1_health_set_state(nullptr, RK1_HEALTH_APP_OK), -EINVAL);
    CHECK_IS(rk1_health_set_fault_bits(nullptr, 1), -EINVAL);
    CHECK_IS(rk1_health_client_status(nullptr), -EINVAL);
    rk1_health_client_close(nullptr);
}

void test_wrong_options() {
    const FakeService service("wrong-options");
    using Options = rk1_health_client_options_t;
    const std::pair<const char *, std::function<void(Options &)>> mistakes[] = {
        {"structure", [](Options &o) { o.structure_size = 0; }},
        {"period 0", [](Options &o) { o.heartbeat_period_ms = 0; }},
        {"period", [](Options &o) { o.heartbeat_period_ms = 60001; }},
        {"missed 0", [](Options &o) { o.allowed_missed_heartbeats = 0; }},
        {"missed", [](Options &o) { o.allowed_missed_heartbeats = 101; }},
        {"startup short", [](Options &o) { o.startup_timeout_ms = 99; }},
        {"startup", [](Options &o) { o.startup_timeout_ms = 3600001; }},
        {"progress", [](Options &o) { o.progress_timeout_ms = 3600001; }},
        {"open", [](Options &o) { o.open_timeout_ms = 10001; }},
        {"no name", [](Options &o) { o.app_name[0] = '\0'; }},
        {"long name", [](Options &o) { std::memset(o.app_name, 'x', sizeof(o.app_name)); }},
        {"long version", [](Options &o) { std::memset(o.app_version, 'x', sizeof(o.app_version)); }},
        {"long path", [](Options &o) { std::memset(o.socket_path, 'x', sizeof(o.socket_path)); }},
    };
    const int threads_before = threads();
    for (const auto &mistake : mistakes) {
        Options options = options_for(service.path);
        mistake.second(options);
        rk1_health_client_t *client = rk1_health_client_open(&options);
        if (!CHECK(client != nullptr) || !CHECK_IS(rk1_health_client_status(client), -EINVAL)) {
            std::printf("    with: %s\n", mistake.first);
        }
        CHECK_IS(rk1_health_heartbeat(client), 0);   // the application runs on
        CHECK(threads_become(threads_before));
        rk1_health_client_close(client);
    }
    CHECK_IS(service.accept_one(200), -1);           // and nobody bothers the service
}

// A program built with an older and shorter structure
void test_short_structure() {
    const FakeService service("short-structure");
    rk1_health_client_options_t options = options_for(service.path);
    options.heartbeat_period_ms = 40;
    std::strcpy(options.app_name, "old");
    options.structure_size = offsetof(rk1_health_client_options_t, app_version);
    std::memset(options.app_version, 'x', sizeof(options.app_version) + sizeof(options.socket_path));   // foreign memory
    setenv("RK1_UAV_HEALTH_SOCKET", service.path.c_str(), 1);
    Registration registration;
    rk1_health_client_t *client = open_registered(service, registration, options);
    CHECK_IS(registration.request.heartbeat_period_ms, 40);
    CHECK(std::strcmp(registration.request.app_name, "old") == 0 && registration.request.app_version[0] == '\0');
    rk1_health_client_close(client);
    unsetenv("RK1_UAV_HEALTH_SOCKET");
}

void test_registration() {
    const FakeService service("registration");
    const int files_before = entries("/proc/self/fd");
    const int threads_before = threads();
    Registration registration;
    rk1_health_client_options_t options = options_for(service.path);
    options.heartbeat_period_ms = 20;
    options.allowed_missed_heartbeats = 3;
    options.startup_timeout_ms = 4000;
    options.progress_timeout_ms = 5000;
    std::strcpy(options.app_name, "导航");
    std::strcpy(options.app_version, "1.2.3");
    rk1_health_client_t *client = open_registered(service, registration, options);
    const rk1_health_register &request = registration.request;
    CHECK_IS(request.header.magic, RK1_HEALTH_MAGIC);
    CHECK_IS(request.header.version, 2);
    CHECK_IS(request.header.type, RK1_HEALTH_MESSAGE_REGISTER);
    CHECK_IS(request.header.size, sizeof(request));
    CHECK_IS(request.heartbeat_period_ms, 20);
    CHECK_IS(request.allowed_missed_heartbeats, 3);
    CHECK_IS(request.startup_timeout_ms, 4000);
    CHECK_IS(request.progress_timeout_ms, 5000);
    CHECK(std::strcmp(request.app_name, "导航") == 0 && std::strcmp(request.app_version, "1.2.3") == 0);
    CHECK_IS(registration.seals & (F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL), F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL);

    const rk1_health_block &block = *registration.block;
    CHECK(block.heartbeats == 0 && block.progress == 0 && block.state == 0 && block.fault_bits == 0 && block.closed == 0);
    CHECK_IS(rk1_health_heartbeat(client), 0);
    CHECK_IS(rk1_health_heartbeat(client), 0);
    CHECK_IS(registration.heartbeats(), 2);
    CHECK_IS(rk1_health_set_progress(client, 0x123456789ABCULL), 0);
    CHECK_IS(block.progress, 0x123456789ABCULL);
    CHECK_IS(rk1_health_set_state(client, RK1_HEALTH_APP_DEGRADED), 0);
    CHECK_IS(block.state, RK1_HEALTH_APP_DEGRADED);
    CHECK_IS(rk1_health_set_state(client, 4), -EINVAL);
    CHECK_IS(block.state, RK1_HEALTH_APP_DEGRADED);
    CHECK_IS(rk1_health_set_fault_bits(client, 0x80000001U), 0);
    CHECK_IS(block.fault_bits, 0x80000001U);

    CHECK(!registration.ended(50));
    rk1_health_client_close(client);
    CHECK(registration.ended(0));
    CHECK(registration.closed());
    CHECK(threads_become(threads_before));
    registration.drop();
    CHECK_IS(entries("/proc/self/fd"), files_before);
}

// At the moment the connection ends, the mark of an orderly end must be there already. Looks often, as fast as it can.
void test_close_order() {
    const FakeService service("close-order");
    for (int i = 0; i < 300; ++i) {
        Registration registration;
        rk1_health_client_options_t options = options_for(service.path);
        rk1_health_client_t *client = open_registered(service, registration, options);
        std::atomic<bool> ready {false};
        bool marked = false;
        std::thread observer([&] {
            char byte;
            ready = true;
            while (recv(registration.fd, &byte, 1, MSG_DONTWAIT) != 0) {
            }
            marked = registration.closed();
        });
        while (!ready) {
        }
        rk1_health_client_close(client);
        observer.join();
        if (!CHECK(marked)) {
            break;
        }
    }
}

// Threads that share a handle: no heartbeat gets lost.
void test_shared_handle() {
    const FakeService service("shared-handle");
    Registration registration;
    rk1_health_client_t *client = open_registered(service, registration, options_for(service.path));
    std::vector<std::thread> workers;
    for (int i = 0; i < 4; ++i) {
        workers.emplace_back([client] {
            for (int n = 0; n < 200000; ++n) {
                rk1_health_heartbeat(client);
            }
        });
    }
    for (std::thread &worker : workers) {
        worker.join();
    }
    CHECK_IS(registration.heartbeats(), 800000);
    rk1_health_client_close(client);
}

// ---- a service that is missing, slow or wrong -----------------------------------------------------------------------

void test_no_service() {
    const std::string name = "no-service";
    const int64_t start = now_ms();
    rk1_health_client_options_t options = options_for(scratch + "/" + name, 5000);
    rk1_health_client_t *client = rk1_health_client_open(&options);
    CHECK(now_ms() - start < 300);   // nothing to wait for
    CHECK_IS(rk1_health_client_status(client), -ENOENT);
    for (int i = 0; i < 10; ++i) {
        CHECK_IS(rk1_health_heartbeat(client), 0);
    }
    usleep(300000);
    const FakeService service(name);     // starts after the application
    Registration registration;
    CHECK(service.take(registration, 2000));
    FakeService::answer(registration, 0);
    CHECK(within(1000, [&] { return rk1_health_client_status(client) == 0; }));
    CHECK_IS(registration.heartbeats(), 10);
    rk1_health_client_close(client);
    CHECK(registration.ended(0) && registration.closed());
}

void test_silent_service() {
    const FakeService service("silent-service");
    int64_t start = now_ms();
    rk1_health_client_options_t options = options_for(service.path, 400);
    rk1_health_client_t *client = rk1_health_client_open(&options);
    const int64_t waited = now_ms() - start;
    CHECK(waited >= 390 && waited < 800);
    CHECK_IS(rk1_health_client_status(client), -EINPROGRESS);
    CHECK_IS(rk1_health_heartbeat(client), 0);
    Registration registration;
    CHECK(service.take(registration, 0));
    CHECK(!registration.ended(300));       // giving up would look like a crash
    FakeService::answer(registration, 0);  // better late than never
    CHECK(within(1000, [&] { return rk1_health_client_status(client) == 0; }));
    CHECK_IS(service.accept_one(300), -1);
    start = now_ms();
    rk1_health_client_close(client);
    CHECK(now_ms() - start < 300);
    // Without an answer the handle can be closed at once as well.
    options.open_timeout_ms = 0;
    start = now_ms();
    client = rk1_health_client_open(&options);
    rk1_health_client_close(client);
    CHECK(now_ms() - start < 300);
}

// Signals interrupt poll(). Neither may they make the wait endless nor end it early. They stop after a second, so that
// a library that waits as long as they come does not block the test.
volatile sig_atomic_t signals_left = 0;

void test_interrupted_open() {
    const FakeService service("interrupted-open");
    struct sigaction action {};
    struct sigaction before {};
    action.sa_handler = [](int) {
        if (--signals_left == 0) {
            const struct itimerval never {};
            setitimer(ITIMER_REAL, &never, nullptr);
        }
    };
    signals_left = 250;
    sigaction(SIGALRM, &action, &before);
    struct itimerval often {{0, 4000}, {0, 4000}};
    setitimer(ITIMER_REAL, &often, nullptr);
    const int64_t start = now_ms();
    const rk1_health_client_options_t options = options_for(service.path, 300);
    rk1_health_client_t *client = rk1_health_client_open(&options);
    const int64_t waited = now_ms() - start;
    CHECK(waited >= 290 && waited < 700);
    CHECK_IS(rk1_health_client_status(client), -EINPROGRESS);
    std::vector<uint8_t> report(RK1_HEALTH_REPORT_MAX);
    const int64_t asked = now_ms();
    CHECK_IS(rk1_health_query(service.path.c_str(), report.data(), report.size(), 300), -ETIMEDOUT);
    CHECK(now_ms() - asked >= 290 && now_ms() - asked < 700);
    often = {};
    setitimer(ITIMER_REAL, &often, nullptr);
    sigaction(SIGALRM, &before, nullptr);
    rk1_health_client_close(client);
}

// Nobody accepts and the queue is full: a blocking connect() would wait for ever.
void test_full_queue() {
    const FakeService service("full-queue", 0);
    std::vector<int> others;
    int fd;
    while ((fd = connect_to(service.path.c_str())) >= 0 && others.size() < 100) {
        others.push_back(fd);
    }
    CHECK_IS(fd, -EAGAIN);
    const rk1_health_client_options_t options = options_for(service.path, 300);
    std::atomic<rk1_health_client_t *> client {nullptr};
    std::thread opener([&] { client = rk1_health_client_open(&options); });
    CHECK(within(1000, [&] { return client != nullptr; }));
    std::vector<uint8_t> report(RK1_HEALTH_REPORT_MAX);
    if (client != nullptr) {
        CHECK_IS(rk1_health_client_status(client), -EAGAIN);
        CHECK_IS(rk1_health_query(service.path.c_str(), report.data(), report.size(), 300), -EAGAIN);
    }
    for (const int other : others) {     // makes room, also for a call that hangs
        close(other);
    }
    while ((fd = service.accept_one(100)) >= 0) {
        close(fd);
    }
    opener.join();
    rk1_health_client_close(client);
}

void test_refused() {
    const FakeService service("refused");
    Registration registration;
    const rk1_health_client_options_t options = options_for(service.path);
    std::thread other([&] {
        if (service.take(registration)) {
            FakeService::answer(registration, -ENOSPC);
        }
    });
    rk1_health_client_t *client = rk1_health_client_open(&options);
    other.join();
    CHECK_IS(rk1_health_client_status(client), -ENOSPC);
    CHECK_IS(rk1_health_heartbeat(client), 0);
    CHECK(registration.ended(500));
    CHECK(service.take(registration, 1000));    // asks once more
    FakeService::answer(registration, -ENOSPC);
    CHECK(registration.ended(500));
    CHECK_IS(service.accept_one(1500), -1);     // and then only every few seconds
    CHECK_IS(rk1_health_client_status(client), -ENOSPC);
    rk1_health_client_close(client);
}

// A service that fails again and again must not be flooded with connections.
void test_failing_service() {
    const FakeService service("failing-service");
    const rk1_health_client_options_t options = options_for(service.path, 0);
    rk1_health_client_t *client = rk1_health_client_open(&options);
    int connections = 0;
    for (const int64_t end = now_ms() + 2000; now_ms() < end;) {
        const int fd = service.accept_one(end - now_ms());
        if (fd >= 0) {
            ++connections;
            close(fd);
        }
    }
    CHECK(connections >= 3 && connections <= 6);   // after 0, 100, 300, 700 and 1500 ms
    CHECK(rk1_health_client_status(client) != 0);
    rk1_health_client_close(client);
}

void test_wrong_answers() {
    const FakeService service("wrong-answers");
    const std::function<void(const Registration &)> answers[] = {
        [](const Registration &r) { FakeService::answer(r, 0, 3); },           // another version of the protocol
        [](const Registration &r) { FakeService::answer(r, 5); },              // no such status
        [](const Registration &r) { send(r.fd, "hello", 5, 0); },
        [](const Registration &r) { send(r.fd, std::string(500, 'x').data(), 500, 0); },
    };
    for (const auto &wrong : answers) {
        Registration registration;
        const rk1_health_client_options_t options = options_for(service.path);
        std::thread other([&] {
            if (service.take(registration)) {
                wrong(registration);
            }
        });
        rk1_health_client_t *client = rk1_health_client_open(&options);
        other.join();
        const int status = rk1_health_client_status(client);
        CHECK(status == -EPROTO || status == -EMSGSIZE);
        rk1_health_client_close(client);
    }
}

void test_restart() {
    const FakeService service("restart");
    Registration registration;
    rk1_health_client_t *client = open_registered(service, registration, options_for(service.path));
    for (int i = 0; i < 25; ++i) {
        rk1_health_heartbeat(client);
    }
    rk1_health_set_progress(client, 77);
    rk1_health_set_state(client, RK1_HEALTH_APP_OK);
    usleep(1200000);
    registration.drop();                       // the service ends ...
    const int64_t start = now_ms();
    CHECK(service.take(registration, 2000));   // ... and the application is back at once
    CHECK(now_ms() - start < 80);
    CHECK(rk1_health_client_status(client) != 0);
    CHECK_IS(rk1_health_heartbeat(client), 0);
    FakeService::answer(registration, 0);
    CHECK(within(1000, [&] { return rk1_health_client_status(client) == 0; }));
    CHECK_IS(registration.heartbeats(), 26);
    CHECK_IS(registration.block->progress, 77);
    CHECK_IS(registration.block->state, RK1_HEALTH_APP_OK);
    CHECK(!registration.closed());
    rk1_health_client_close(client);
    CHECK(registration.ended(0) && registration.closed());
}

// ---- the process around it ------------------------------------------------------------------------------------------

std::string status_field(const std::string &task, const std::string &name) {
    std::ifstream file("/proc/self/task/" + task + "/status");
    for (std::string line; std::getline(file, line);) {
        if (line.compare(0, name.size() + 1, name + ":") == 0) {
            const size_t at = line.find_first_not_of(" \t", name.size() + 1);
            return at == std::string::npos ? "" : line.substr(at);
        }
    }
    return "";
}

// The caller may be pinned to a CPU, may not be an ordinary thread and may expect its signals.
void test_helper_thread() {
    CHECK_IS(in_child([] {
        const FakeService service("helper-thread");
        struct sched_param parameters {};
        CHECK_IS(sched_setscheduler(0, SCHED_BATCH, &parameters), 0);
        const bool real_time = geteuid() == 0;   // on the board
        if (real_time) {
            parameters.sched_priority = 50;
            CHECK_IS(sched_setscheduler(0, SCHED_FIFO, &parameters), 0);
        }
        cpu_set_t of_init;
        CHECK_IS(sched_getaffinity(1, sizeof(of_init), &of_init), 0);
        cpu_set_t one;
        CPU_ZERO(&one);
        CPU_SET(sched_getcpu(), &one);
        CHECK_IS(sched_setaffinity(0, sizeof(one), &one), 0);
        const std::string signals = status_field(std::to_string(getpid()), "SigBlk");
        const rk1_health_client_options_t options = options_for(service.path, 0);
        rk1_health_client_t *client = rk1_health_client_open(&options);
        CHECK(status_field(std::to_string(getpid()), "SigBlk") == signals);
        int found = 0;
        DIR *tasks = opendir("/proc/self/task");
        while (const struct dirent *entry = readdir(tasks)) {
            const pid_t tid = std::atoi(entry->d_name);
            if (tid == 0 || !within(500, [&] { return status_field(entry->d_name, "Name") == "rk1-health"; })) {
                continue;
            }
            ++found;
            CHECK_IS(sched_getscheduler(tid), SCHED_OTHER);
            cpu_set_t allowed;
            CHECK_IS(sched_getaffinity(tid, sizeof(allowed), &allowed), 0);
            CHECK(CPU_EQUAL(&allowed, &of_init) != 0);
            // All but the two that the C library keeps for itself
            const uint64_t blocked = std::strtoull(status_field(entry->d_name, "SigBlk").c_str(), nullptr, 16);
            CHECK_IS(blocked | 1ULL << (SIGKILL - 1) | 1ULL << (SIGSTOP - 1) | 3ULL << 31, ~0ULL);
        }
        closedir(tasks);
        CHECK_IS(found, 1);
        rk1_health_client_close(client);
    }), 0);
}

void test_helper_failure() {
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    const FakeService service("helper-failure");
    for (const bool immediate : {true, false}) {
        Registration registration;
        std::thread other([&] {
            if (service.take(registration) && immediate) {
                FakeService::answer(registration, 0);
            }
        });
        auto options = options_for(service.path, immediate ? 1000 : 0);
        refuse_helper = true;
        auto *client = rk1_health_client_open(&options);
        refuse_helper = false;
        other.join();
        CHECK_IS(rk1_health_client_status(client), -EAGAIN);
        CHECK_IS(rk1_health_heartbeat(client), 0);
        CHECK(registration.ended(200) && registration.closed());
        rk1_health_client_close(client);
    }
#endif
}

// A child made with fork() has the descriptors of its parent but not the helper thread.
void test_fork() {
    const FakeService service("fork");
    Registration registration;
    rk1_health_client_t *client = open_registered(service, registration, options_for(service.path));
    const int64_t start = now_ms();
    CHECK_IS(in_child([client] {
        alarm(3);
        rk1_health_client_close(client);
    }), 0);
    CHECK(now_ms() - start < 1000);
    CHECK(!registration.ended(200));
    CHECK(!registration.closed());
    CHECK_IS(rk1_health_heartbeat(client), 0);
    CHECK_IS(registration.heartbeats(), 1);
    CHECK_IS(rk1_health_client_status(client), 0);
    // Programs that the application starts do not keep its registration alive.
    const pid_t program = fork();
    if (program == 0) {
        execlp("sleep", "sleep", "5", static_cast<char *>(nullptr));
        _exit(127);
    }
    if (!CHECK(program > 1)) {
        rk1_health_client_close(client);
        return;
    }
    usleep(200000);
    rk1_health_client_close(client);
    CHECK(registration.ended(500));
    kill(program, SIGKILL);
    waitpid(program, nullptr, 0);
}

void test_end_without_close() {
    for (const int how : {0, SIGKILL, SIGSEGV}) {
        const FakeService service("end-without-close");
        const pid_t child = start_child([&] {
            const rk1_health_client_options_t options = options_for(service.path);
            rk1_health_client_t *client = rk1_health_client_open(&options);
            rk1_health_heartbeat(client);
            if (how != 0) {
                signal(how, SIG_DFL);
                raise(how);
            }
        });
        Registration registration;
        if (CHECK(service.take(registration))) {
            FakeService::answer(registration, 0);
        }
        CHECK_IS(result_of(child), -how);
        CHECK(registration.ended(500));
        CHECK(!registration.closed());
        CHECK_IS(registration.heartbeats(), 1);
    }
}

// Every system call would end this process, and allocations and locks are counted.
void test_real_time_calls() {
    const FakeService service("real-time-calls");
    for (const bool registered : {true, false}) {
        const int result = in_child([&] {
            const rk1_health_client_options_t options = options_for(registered ? service.path : scratch + "/none", 0);
            rk1_health_client_t *client = rk1_health_client_open(&options);
            const struct sock_filter program[] = {
                BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
                BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_exit_group, 0, 1),
                BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
                BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
            };
            const struct sock_fprog filter = {4, const_cast<struct sock_filter *>(program)};
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
            usleep(50000);   // the helper thread has done what it does at its start
            allocations = 0;
            locks = 0;
#endif
            if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0 || prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &filter) != 0) {
                _exit(77);
            }
            int wrong = 0;
            for (uint64_t i = 1; i <= 1000000; ++i) {
                wrong += rk1_health_heartbeat(client) != 0 ? 1 : 0;
                wrong += rk1_health_set_progress(client, i) != 0 ? 1 : 0;
                wrong += rk1_health_set_state(client, RK1_HEALTH_APP_OK) != 0 ? 1 : 0;
                wrong += rk1_health_set_fault_bits(client, 0) != 0 ? 1 : 0;
                wrong += rk1_health_set_state(client, 9) != -EINVAL ? 1 : 0;
            }
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
            wrong += allocations != 0 ? 1 : 0;
            wrong += locks != 0 ? 1 : 0;
#endif
            syscall(SYS_exit_group, wrong == 0 ? 0 : 1);
        });
        if (result == 77) {
            std::printf("  [SKIPPED] no system call filters here\n");
        } else {
            CHECK_IS(result, 0);
        }
    }
}

// ---- queries --------------------------------------------------------------------------------------------------------

void test_query() {
    std::vector<uint8_t> data(RK1_HEALTH_REPORT_MAX);
    CHECK_IS(rk1_health_query((scratch + "/nobody").c_str(), data.data(), data.size(), 1000), -ENOENT);
    CHECK_IS(rk1_health_query(std::string(200, 'x').c_str(), data.data(), data.size(), 1000), -ENAMETOOLONG);
    CHECK_IS(rk1_health_query(nullptr, nullptr, 0, 1000), -ENOBUFS);
    CHECK_IS(rk1_health_query(nullptr, data.data(), sizeof(rk1_health_report) - 1, 1000), -ENOBUFS);

    const FakeService service("query");
    const int64_t start = now_ms();
    CHECK_IS(rk1_health_query(service.path.c_str(), data.data(), data.size(), 300), -ETIMEDOUT);
    CHECK(now_ms() - start >= 290 && now_ms() - start < 700);
    close(service.accept_one(0));

    rk1_health_report report {};
    fill_header(report.header, RK1_HEALTH_MESSAGE_REPORT, sizeof(report));
    report.active_faults = 42;
    const auto asked_with_answer = [&](const void *answer, size_t size) {
        std::thread other([&] {
            const int fd = service.accept_one(1000);
            rk1_health_header question {};
            wait_readable(fd, -1, 1000);
            CHECK_IS(receive_message(fd, &question, sizeof(question)), sizeof(question));
            CHECK(question.magic == RK1_HEALTH_MAGIC && question.type == RK1_HEALTH_MESSAGE_QUERY && question.version == 2);
            if (size != 0) {
                send(fd, answer, size, 0);
            }
            close(fd);
        });
        const int result = rk1_health_query(service.path.c_str(), data.data(), sizeof(report) + 100, 1000);
        other.join();
        return result;
    };
    CHECK_IS(asked_with_answer(&report, sizeof(report)), sizeof(report));
    rk1_health_report got;
    std::memcpy(&got, data.data(), sizeof(got));
    CHECK_IS(got.active_faults, 42);
    CHECK_IS(asked_with_answer(nullptr, 0), -EPROTO);
    CHECK_IS(asked_with_answer("no", 2), -EPROTO);
    CHECK_IS(asked_with_answer(&report, sizeof(report) - 8), -EPROTO);
    CHECK_IS(asked_with_answer(std::string(1000, '\0').data(), 1000), -ENOBUFS);
    report.header.version = 3;
    CHECK_IS(asked_with_answer(&report, sizeof(report)), -EPROTO);
    rk1_health_reply refusal {};
    fill_header(refusal.header, RK1_HEALTH_MESSAGE_REPLY, sizeof(refusal));
    CHECK_IS(asked_with_answer(&refusal, sizeof(refusal)), -EPROTO);
}

void test_environment() {
    const FakeService service("environment");
    setenv("RK1_UAV_HEALTH_SOCKET", service.path.c_str(), 1);
    rk1_health_client_t *client = rk1_health_client_open(nullptr);   // all defaults
    Registration registration;
    CHECK(service.take(registration, 1000));
    CHECK(std::strcmp(registration.request.app_name, "health_client_test") == 0);
    CHECK_IS(registration.request.heartbeat_period_ms, 250);
    rk1_health_client_close(client);
    const FakeService chosen("chosen");
    const rk1_health_client_options_t options = options_for(chosen.path, 0);
    client = rk1_health_client_open(&options);
    CHECK(chosen.take(registration, 1000));       // a path in the options counts more
    rk1_health_client_close(client);
    unsetenv("RK1_UAV_HEALTH_SOCKET");
}

void test_nothing_left() {
    const FakeService service("nothing-left");
    const int files_before = entries("/proc/self/fd");
    const int threads_before = threads();
    for (int i = 0; i < 200; ++i) {
        const bool registered = i % 2 == 0;
        const rk1_health_client_options_t options = options_for(registered ? service.path : scratch + "/none", 0);
        rk1_health_client_t *client = rk1_health_client_open(&options);
        rk1_health_heartbeat(client);
        rk1_health_client_close(client);
        if (registered) {
            close(service.accept_one(1000));
        }
    }
    CHECK_IS(entries("/proc/self/fd"), files_before);
    CHECK(threads_become(threads_before));
    std::ifstream maps("/proc/self/maps");
    int blocks = 0;
    for (std::string line; std::getline(maps, line);) {
        blocks += line.find("memfd:rk1-uav-health") != std::string::npos ? 1 : 0;   // the path of this program may have the name, too
    }
    CHECK_IS(blocks, 0);
}

// Whether every helper thread of the library has gone. A thread that has been joined is still listed for up to a few
// milliseconds: without this wait the next test would take it for one of its own when it counts the threads.
bool helpers_gone() {
    return within(500, [] {
        bool none = true;
        DIR *tasks = opendir("/proc/self/task");
        while (const struct dirent *entry = readdir(tasks)) {
            none = none && status_field(entry->d_name, "Name") != "rk1-health";
        }
        closedir(tasks);
        return none;
    });
}

}  // namespace

int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_DFL);
    unsetenv("RK1_UAV_HEALTH_SOCKET");
    char folder[] = "/tmp/rk1-health-client-XXXXXX";
    if (mkdtemp(folder) == nullptr) {
        std::perror("mkdtemp");
        return 1;
    }
    scratch = folder;
    const std::pair<const char *, std::function<void()>> tests[] = {
        {"options", test_options},                   {"null-handle", test_null_handle},
        {"wrong-options", test_wrong_options},       {"short-structure", test_short_structure},
        {"registration", test_registration},         {"close-order", test_close_order},
        {"shared-handle", test_shared_handle},       {"no-service", test_no_service},
        {"silent-service", test_silent_service},     {"interrupted-open", test_interrupted_open},
        {"full-queue", test_full_queue},             {"refused", test_refused},
        {"failing-service", test_failing_service},   {"wrong-answers", test_wrong_answers},
        {"restart", test_restart},                   {"helper-thread", test_helper_thread},
        {"helper-failure", test_helper_failure},
        {"fork", test_fork},                         {"end-without-close", test_end_without_close},
        {"real-time-calls", test_real_time_calls},   {"query", test_query},
        {"environment", test_environment},           {"nothing-left", test_nothing_left},
    };
    int run = 0;
    for (const auto &test : tests) {
        if (argc > 1 && std::strcmp(argv[1], test.first) != 0) {
            continue;
        }
        ++run;
        const int before = failures;
        const int64_t start = now_ms();
        test.second();
        CHECK(helpers_gone());
        std::printf("%-18s %s (%.1f s)\n", test.first, failures == before ? "ok" : "FAILED",
                    static_cast<double>(now_ms() - start) / 1000);
        std::fflush(stdout);
    }
    if (rmdir(folder) != 0) {
        std::printf("something was left in %s\n", folder);
        ++failures;
    }
    std::printf("%d checks, %d unexpected%s\n", checks, failures, SANITIZED ? " (with a sanitizer)" : "");
    return failures == 0 && run != 0 ? 0 : 1;
}
