#include "transport.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace rk1::health {

uint64_t monotonic_ns() {
    struct timespec now {};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<uint64_t>(now.tv_sec) * 1000000000U + static_cast<uint64_t>(now.tv_nsec);
}

const char *socket_path_or_default(const char *path) {
    if (path != nullptr && path[0] != '\0') {
        return path;
    }
    const char *chosen = getenv("RK1_UAV_HEALTH_SOCKET");
    return chosen != nullptr && chosen[0] != '\0' ? chosen : RK1_HEALTH_DEFAULT_SOCKET;
}

int connect_to(const char *path) {
    struct sockaddr_un address {};
    address.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(address.sun_path)) {
        return -ENAMETOOLONG;
    }
    strcpy(address.sun_path, path);
    // Not blocking: when the queue of the listening socket is full, connect() fails with EAGAIN instead of waiting.
    const int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        return -errno;
    }
    if (connect(fd, reinterpret_cast<const struct sockaddr *>(&address), sizeof(address)) != 0) {
        const int error = errno;
        close(fd);
        return -error;
    }
    return fd;
}

int send_message(int fd, const void *data, size_t size, int passed_fd) {
    struct iovec part {const_cast<void *>(data), size};
    struct msghdr message {};
    message.msg_iov = &part;
    message.msg_iovlen = 1;
    alignas(struct cmsghdr) char control[CMSG_SPACE(sizeof(int))] {};
    if (passed_fd >= 0) {
        message.msg_control = control;
        message.msg_controllen = sizeof(control);
        struct cmsghdr *header = CMSG_FIRSTHDR(&message);
        header->cmsg_level = SOL_SOCKET;
        header->cmsg_type = SCM_RIGHTS;
        header->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(header), &passed_fd, sizeof(int));
    }
    ssize_t sent;
    do {
        sent = sendmsg(fd, &message, MSG_NOSIGNAL | MSG_DONTWAIT);
    } while (sent < 0 && errno == EINTR);
    return sent < 0 ? -errno : 0;
}

int receive_message(int fd, void *data, size_t size, int *passed_fd) {
    struct iovec part {data, size};
    struct msghdr message {};
    message.msg_iov = &part;
    message.msg_iovlen = 1;
    alignas(struct cmsghdr) char control[CMSG_SPACE(sizeof(int))] {};
    message.msg_control = control;
    message.msg_controllen = sizeof(control);
    if (passed_fd != nullptr) {
        *passed_fd = -1;
    }
    ssize_t received;
    do {
        received = recvmsg(fd, &message, MSG_CMSG_CLOEXEC | MSG_DONTWAIT);
    } while (received < 0 && errno == EINTR);
    if (received < 0) {
        return -errno;
    }
    // Every descriptor that arrives must end up with the caller or be closed, whatever the message is worth.
    const bool usable = (message.msg_flags & MSG_TRUNC) == 0;
    for (struct cmsghdr *header = CMSG_FIRSTHDR(&message); header != nullptr; header = CMSG_NXTHDR(&message, header)) {
        if (header->cmsg_level != SOL_SOCKET || header->cmsg_type != SCM_RIGHTS) {
            continue;
        }
        const size_t count = (header->cmsg_len - CMSG_LEN(0)) / sizeof(int);
        for (size_t i = 0; i < count; ++i) {
            int descriptor;
            memcpy(&descriptor, CMSG_DATA(header) + i * sizeof(int), sizeof(int));
            if (usable && passed_fd != nullptr && *passed_fd < 0) {
                *passed_fd = descriptor;
            } else {
                close(descriptor);
            }
        }
    }
    return usable ? static_cast<int>(received) : -EMSGSIZE;
}

Wait wait_readable(int fd, int stop_fd, int64_t timeout_ms) {
    const uint64_t end = monotonic_ns() + static_cast<uint64_t>(timeout_ms < 0 ? 0 : timeout_ms) * 1000000U;
    struct pollfd watched[2] = {{fd, POLLIN, 0}, {stop_fd, POLLIN, 0}};   // poll() ignores a negative stop_fd
    for (;;) {
        int left = -1;
        if (timeout_ms >= 0) {
            const uint64_t now = monotonic_ns();
            left = now < end ? static_cast<int>((end - now + 999999U) / 1000000U) : 0;
        }
        const int ready = poll(watched, 2, left);
        if (ready > 0) {
            return watched[1].revents != 0 ? Wait::Stopped : Wait::Readable;
        }
        if (ready == 0) {
            return Wait::TimeOver;
        }
        if (errno != EINTR) {
            return Wait::Readable;   // the next receive reports what is wrong
        }
    }
}

void fill_header(rk1_health_header &header, uint16_t type, size_t size) {
    header.magic = RK1_HEALTH_MAGIC;
    header.version = RK1_HEALTH_PROTOCOL_VERSION;
    header.type = type;
    header.size = static_cast<uint32_t>(size);
    header.reserved = 0;
}

int create_block(int &memfd, rk1_health_block *&block) {
    const int fd = memfd_create("rk1-uav-health", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0) {
        return -errno;
    }
    void *memory = MAP_FAILED;
    if (ftruncate(fd, sizeof(rk1_health_block)) == 0 &&
        fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL) == 0) {
        memory = mmap(nullptr, sizeof(rk1_health_block), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    }
    if (memory == MAP_FAILED) {
        const int error = errno;
        close(fd);
        return -error;
    }
    memfd = fd;
    block = static_cast<rk1_health_block *>(memory);
    // Writing also brings the page into memory: the real-time calls never meet a page fault.
    block->magic = RK1_HEALTH_MAGIC;
    block->version = RK1_HEALTH_PROTOCOL_VERSION;
    block->size = sizeof(rk1_health_block);
    return 0;
}

int map_block(int memfd, const rk1_health_block *&block) {
    // Reading memory behind the end of a file that has shrunk would kill the service with SIGBUS. Only a memfd whose
    // size is sealed is accepted, so no application can do that.
    const int seals = fcntl(memfd, F_GET_SEALS);
    struct stat info {};
    if (seals < 0 || (seals & F_SEAL_SHRINK) == 0 || fstat(memfd, &info) != 0 ||
        info.st_size != static_cast<off_t>(sizeof(rk1_health_block))) {
        return -EINVAL;
    }
    void *memory = mmap(nullptr, sizeof(rk1_health_block), PROT_READ, MAP_SHARED, memfd, 0);
    if (memory == MAP_FAILED) {
        return -errno;
    }
    const auto *candidate = static_cast<const rk1_health_block *>(memory);
    if (candidate->magic != RK1_HEALTH_MAGIC || candidate->version != RK1_HEALTH_PROTOCOL_VERSION ||
        candidate->size != sizeof(rk1_health_block)) {
        munmap(memory, sizeof(rk1_health_block));
        return -EINVAL;
    }
    block = candidate;
    return 0;
}

}  // namespace rk1::health
