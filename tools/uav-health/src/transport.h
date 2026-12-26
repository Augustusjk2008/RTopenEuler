// Messages, connections and the shared status block, used by the client library and by the service.
// Nothing here needs the C++ library, so that C programs can link the client library without it.
#ifndef RK1_UAV_HEALTH_TRANSPORT_H
#define RK1_UAV_HEALTH_TRANSPORT_H

#include <cstddef>
#include <cstdint>

#include "rk1/uav_health_protocol.h"

namespace rk1::health {

uint64_t monotonic_ns();

// path if it is not empty, else $RK1_UAV_HEALTH_SOCKET, else the default socket
const char *socket_path_or_default(const char *path);

// These return a negative errno when they fail and never block.
int connect_to(const char *path);
int send_message(int fd, const void *data, size_t size, int passed_fd = -1);
// Returns the size of the message, or 0 at the end of the connection. passed_fd (may be null) receives the descriptor
// that came with the message, or -1; further descriptors are closed. -EMSGSIZE: the message is longer than size.
int receive_message(int fd, void *data, size_t size, int *passed_fd = nullptr);

enum class Wait { TimeOver, Readable, Stopped };
// Waits until fd is readable or closed, or stop_fd (if not negative) is readable. timeout_ms < 0: no limit.
Wait wait_readable(int fd, int stop_fd, int64_t timeout_ms);

void fill_header(rk1_health_header &header, uint16_t type, size_t size);

// The application creates its block, with a size that nobody can change any more; the service maps it read-only.
int create_block(int &memfd, rk1_health_block *&block);
int map_block(int memfd, const rk1_health_block *&block);

}  // namespace rk1::health

#endif
