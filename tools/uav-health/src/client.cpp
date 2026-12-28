// The client library. The application owns its status block: the real-time calls always write there, whatever the
// service does. A sleeping helper thread keeps the registration alive; it is the only one that ever waits for the service.
#include "rk1/uav_health.h"

#include "transport.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <unistd.h>

using namespace rk1::health;

struct rk1_health_client {
    rk1_health_block *block;   // never changes after open(): the real-time calls use nothing else
    int status;                // written by open() and the helper, read by any thread
    int memfd;                 // the block, sent to the service with every registration
    int sock;                  // connection to the service; open() uses it first, then only the helper
    int stop_fd;               // eventfd: close() tells the helper to end
    pid_t owner;               // the process that opened the handle, not a child made with fork()
    pthread_t helper;
    bool helper_runs;
    char socket_path[RK1_HEALTH_SOCKET_PATH_MAX];
    rk1_health_register request;
    rk1_health_block local;    // used when there is no shared block: the calls still work, nobody watches
};

namespace {

static_assert(sizeof(rk1_health_register::app_name) == RK1_HEALTH_APP_NAME_MAX &&
              sizeof(rk1_health_register::app_version) == RK1_HEALTH_APP_VERSION_MAX);

constexpr int64_t FIRST_PAUSE_MS = 100;
constexpr int64_t LONGEST_PAUSE_MS = 5000;

void set_status(rk1_health_client &client, int status) {
    __atomic_store_n(&client.status, status, __ATOMIC_RELEASE);
}

bool terminated(const char *text, size_t size) {
    return memchr(text, '\0', size) != nullptr;
}

int check_options(const rk1_health_client_options_t *given, rk1_health_client_options_t &options) {
    rk1_health_client_options_init(&options);
    if (given != nullptr) {
        // A program built with an older, shorter structure keeps the defaults for what it does not know.
        if (given->structure_size < offsetof(rk1_health_client_options_t, app_version)) {
            return -EINVAL;
        }
        const size_t known = sizeof(options);
        memcpy(&options, given, given->structure_size < known ? given->structure_size : known);
        options.structure_size = sizeof(options);
    }
    const bool good = options.heartbeat_period_ms >= 1 && options.heartbeat_period_ms <= 60000 &&
                      options.allowed_missed_heartbeats >= 1 && options.allowed_missed_heartbeats <= 100 &&
                      options.startup_timeout_ms >= 100 && options.startup_timeout_ms <= 3600000 &&
                      options.progress_timeout_ms <= 3600000 && options.open_timeout_ms <= 10000 &&
                      options.app_name[0] != '\0' && terminated(options.app_name, sizeof(options.app_name)) &&
                      terminated(options.app_version, sizeof(options.app_version)) &&
                      terminated(options.socket_path, sizeof(options.socket_path));
    return good ? 0 : -EINVAL;
}

int prepare(rk1_health_client &client, const rk1_health_client_options_t &options) {
    const char *path = socket_path_or_default(options.socket_path);
    if (strlen(path) >= sizeof(client.socket_path)) {
        return -ENAMETOOLONG;
    }
    strcpy(client.socket_path, path);
    fill_header(client.request.header, RK1_HEALTH_MESSAGE_REGISTER, sizeof(client.request));
    client.request.heartbeat_period_ms = options.heartbeat_period_ms;
    client.request.allowed_missed_heartbeats = options.allowed_missed_heartbeats;
    client.request.startup_timeout_ms = options.startup_timeout_ms;
    client.request.progress_timeout_ms = options.progress_timeout_ms;
    strcpy(client.request.app_name, options.app_name);
    strcpy(client.request.app_version, options.app_version);
    client.stop_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (client.stop_fd < 0) {
        return -errno;
    }
    return create_block(client.memfd, client.block);
}

void disconnect(rk1_health_client &client) {
    close(client.sock);
    client.sock = -1;
}

// Connects and sends the registration. -EINPROGRESS: sent, the answer is still to come.
int request_registration(rk1_health_client &client) {
    client.sock = connect_to(client.socket_path);
    if (client.sock < 0) {
        const int error = client.sock;
        client.sock = -1;
        return error;
    }
    const int error = send_message(client.sock, &client.request, sizeof(client.request), client.memfd);
    if (error != 0) {
        disconnect(client);
        return error;
    }
    return -EINPROGRESS;
}

// 0 = registered, -EAGAIN = no answer yet, anything else = refused, or the service has gone
int read_answer(const rk1_health_client &client) {
    rk1_health_reply reply {};
    const int size = receive_message(client.sock, &reply, sizeof(reply));
    if (size < 0) {
        return size;
    }
    if (size == 0) {
        return -ECONNRESET;
    }
    if (size != static_cast<int>(sizeof(reply)) || reply.header.magic != RK1_HEALTH_MAGIC ||
        reply.header.type != RK1_HEALTH_MESSAGE_REPLY || reply.header.version != RK1_HEALTH_PROTOCOL_VERSION ||
        reply.status > 0) {
        return -EPROTO;
    }
    return reply.status;
}

// The first registration, in the thread that calls open(). When the service does not answer in time the connection
// stays open for the helper: closing it would look like an application that died.
int register_first(rk1_health_client &client, uint32_t timeout_ms) {
    int status = request_registration(client);
    if (status != -EINPROGRESS) {
        return status;
    }
    if (wait_readable(client.sock, -1, timeout_ms) == Wait::Readable) {
        status = read_answer(client);
        if (status == -EAGAIN) {
            return -EINPROGRESS;
        }
        if (status != 0) {
            disconnect(client);
        }
    }
    return status;
}

void *keep_registered(void *argument) {
    rk1_health_client &client = *static_cast<rk1_health_client *>(argument);
    int64_t pause = FIRST_PAUSE_MS;
    uint64_t registered_ns = monotonic_ns();
    for (;;) {
        if (client.sock < 0) {
            if (wait_readable(client.stop_fd, -1, pause) != Wait::TimeOver) {
                return nullptr;
            }
            set_status(client, request_registration(client));
            pause = pause * 2 < FIRST_PAUSE_MS ? FIRST_PAUSE_MS : pause * 2 > LONGEST_PAUSE_MS ? LONGEST_PAUSE_MS : pause * 2;
            continue;
        }
        if (wait_readable(client.sock, client.stop_fd, -1) == Wait::Stopped) {
            return nullptr;
        }
        const int answer = read_answer(client);
        if (answer == -EAGAIN) {
            continue;
        }
        const bool was_registered = client.status == 0;
        if (answer == 0) {
            if (!was_registered) {
                registered_ns = monotonic_ns();
                set_status(client, 0);
            }
            continue;
        }
        disconnect(client);
        set_status(client, answer);
        if (was_registered && monotonic_ns() - registered_ns > 1000000000U) {
            pause = 0;                  // the service restarts: be there at once
        } else if (answer != -ECONNRESET) {
            pause = LONGEST_PAUSE_MS;   // refused: it will not change its mind soon
        }
    }
}

// The helper is an ordinary thread, whoever calls open(): not real-time, no signals, and on the CPUs where the system
// runs its ordinary programs (those of PID 1) even when the caller is pinned to a CPU of a real-time loop.
int start_helper(rk1_health_client &client) {
    pthread_attr_t attributes;
    int error = pthread_attr_init(&attributes);
    if (error != 0) {
        return -error;
    }
    struct sched_param ordinary {};
    pthread_attr_setinheritsched(&attributes, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&attributes, SCHED_OTHER);
    pthread_attr_setschedparam(&attributes, &ordinary);
    pthread_attr_setstacksize(&attributes, 256 * 1024);
    cpu_set_t cpus;
    const bool have_cpus = sched_getaffinity(1, sizeof(cpus), &cpus) == 0;
    if (have_cpus) {
        pthread_attr_setaffinity_np(&attributes, sizeof(cpus), &cpus);
    }
    sigset_t all;
    sigset_t before;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &before);
    error = pthread_create(&client.helper, &attributes, keep_registered, &client);
    if (error != 0 && have_cpus && sched_getaffinity(0, sizeof(cpus), &cpus) == 0) {
        pthread_attr_setaffinity_np(&attributes, sizeof(cpus), &cpus);   // a cpuset may forbid the CPUs of PID 1
        error = pthread_create(&client.helper, &attributes, keep_registered, &client);
    }
    pthread_sigmask(SIG_SETMASK, &before, nullptr);
    pthread_attr_destroy(&attributes);
    client.helper_runs = error == 0;
    if (client.helper_runs) {
        pthread_setname_np(client.helper, "rk1-health");
    }
    return -error;
}

}  // namespace

extern "C" {

void rk1_health_client_options_init(rk1_health_client_options_t *options) {
    if (options == nullptr) {
        return;
    }
    memset(options, 0, sizeof(*options));
    options->structure_size = sizeof(*options);
    options->heartbeat_period_ms = 250;
    options->allowed_missed_heartbeats = 2;
    options->startup_timeout_ms = 30000;
    options->open_timeout_ms = 500;
    strncpy(options->app_name, program_invocation_short_name, sizeof(options->app_name) - 1);
    if (options->app_name[0] == '\0') {
        strcpy(options->app_name, "unnamed");
    }
}

rk1_health_client_t *rk1_health_client_open(const rk1_health_client_options_t *given) {
    auto *client = static_cast<rk1_health_client *>(calloc(1, sizeof(rk1_health_client)));
    if (client == nullptr) {
        return nullptr;
    }
    client->block = &client->local;
    client->memfd = -1;
    client->sock = -1;
    client->stop_fd = -1;
    client->owner = getpid();
    rk1_health_client_options_t options;
    int status = check_options(given, options);
    if (status == 0) {
        status = prepare(*client, options);
        if (status == 0) {
            set_status(*client, register_first(*client, options.open_timeout_ms));
            status = start_helper(*client);
            if (status == 0) {
                return client;
            }
            // No one can notice a disconnect or finish a pending registration. Withdraw cleanly
            // even when the first answer was successful. The real-time calls still have their block.
            __atomic_store_n(&client->block->closed, 1U, __ATOMIC_RELEASE);
            if (client->sock >= 0) {
                disconnect(*client);
            }
        }
    }
    set_status(*client, status);
    return client;
}

void rk1_health_client_close(rk1_health_client_t *client) {
    if (client == nullptr) {
        return;
    }
    if (client->owner == getpid()) {
        // First the mark, then the end of the connection: the service then knows that this is not a crash.
        __atomic_store_n(&client->block->closed, 1U, __ATOMIC_RELEASE);
        if (client->helper_runs) {
            eventfd_write(client->stop_fd, 1);
            pthread_join(client->helper, nullptr);
        }
    }
    if (client->sock >= 0) {
        close(client->sock);
    }
    if (client->stop_fd >= 0) {
        close(client->stop_fd);
    }
    if (client->memfd >= 0) {
        close(client->memfd);
        munmap(client->block, sizeof(rk1_health_block));
    }
    free(client);
}

int rk1_health_client_status(const rk1_health_client_t *client) {
    return client == nullptr ? -EINVAL : __atomic_load_n(&client->status, __ATOMIC_ACQUIRE);
}

int rk1_health_heartbeat(rk1_health_client_t *client) {
    if (client == nullptr) {
        return -EINVAL;
    }
    __atomic_fetch_add(&client->block->heartbeats, 1U, __ATOMIC_RELAXED);
    return 0;
}

int rk1_health_set_progress(rk1_health_client_t *client, uint64_t progress) {
    if (client == nullptr) {
        return -EINVAL;
    }
    __atomic_store_n(&client->block->progress, progress, __ATOMIC_RELAXED);
    return 0;
}

int rk1_health_set_state(rk1_health_client_t *client, uint32_t state) {
    if (client == nullptr || state > RK1_HEALTH_APP_FAILED) {
        return -EINVAL;
    }
    __atomic_store_n(&client->block->state, state, __ATOMIC_RELAXED);
    return 0;
}

int rk1_health_set_fault_bits(rk1_health_client_t *client, uint32_t fault_bits) {
    if (client == nullptr) {
        return -EINVAL;
    }
    __atomic_store_n(&client->block->fault_bits, fault_bits, __ATOMIC_RELAXED);
    return 0;
}

int rk1_health_query(const char *socket_path, void *buffer, size_t size, uint32_t timeout_ms) {
    if (buffer == nullptr || size < sizeof(rk1_health_report)) {
        return -ENOBUFS;
    }
    const int fd = connect_to(socket_path_or_default(socket_path));
    if (fd < 0) {
        return fd;
    }
    rk1_health_header question {};
    fill_header(question, RK1_HEALTH_MESSAGE_QUERY, sizeof(question));
    int result = send_message(fd, &question, sizeof(question));
    if (result == 0) {
        result = wait_readable(fd, -1, timeout_ms) == Wait::Readable ? receive_message(fd, buffer, size) : -ETIMEDOUT;
    }
    close(fd);
    if (result < 0) {
        return result == -EMSGSIZE ? -ENOBUFS : result;
    }
    rk1_health_header header {};
    if (static_cast<size_t>(result) < sizeof(header)) {
        return -EPROTO;
    }
    memcpy(&header, buffer, sizeof(header));
    if (header.magic != RK1_HEALTH_MAGIC || header.version != RK1_HEALTH_PROTOCOL_VERSION ||
        header.type != RK1_HEALTH_MESSAGE_REPORT || header.size != static_cast<uint32_t>(result) ||
        static_cast<size_t>(result) < sizeof(rk1_health_report)) {
        return -EPROTO;
    }
    return result;
}

}  // extern "C"
