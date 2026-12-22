#include "app/gateway.h"

#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/DDS/Gateway/DdsGatewayLocalBus.h"
#include "MB_DDF/Debug/Logger.h"
#include "app_config.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace app {

std::shared_ptr<UdpEndpoint> UdpEndpoint::open(const std::string& peer_ip, std::uint16_t port) {
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons(port);
    sockaddr_in peer = local;
    if (inet_pton(AF_INET, peer_ip.c_str(), &peer.sin_addr) != 1) {
        LOG_ERROR << "gateway: not an IPv4 address: " << peer_ip;
        return nullptr;
    }
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    // connect 之后内核只收这个对端发来的包，其他来源一律丢弃
    if (fd < 0 || bind(fd, reinterpret_cast<const sockaddr*>(&local), sizeof local) != 0 ||
        connect(fd, reinterpret_cast<const sockaddr*>(&peer), sizeof peer) != 0) {
        LOG_ERROR << "gateway: cannot open UDP port " << port << ": " << std::strerror(errno);
        if (fd >= 0) close(fd);
        return nullptr;
    }
    return std::shared_ptr<UdpEndpoint>(new UdpEndpoint(fd));
}

UdpEndpoint::~UdpEndpoint() { close(fd_); }

bool UdpEndpoint::send(const std::uint8_t* data, std::size_t size) {
    return ::send(fd_, data, size, MSG_DONTWAIT | MSG_NOSIGNAL) == static_cast<ssize_t>(size);
}

std::int32_t UdpEndpoint::receive(std::uint8_t* data, std::size_t capacity, std::uint32_t timeout_us) {
    pollfd ready{fd_, POLLIN, 0};
    const timespec timeout{timeout_us / 1'000'000, static_cast<long>(timeout_us % 1'000'000) * 1000};
    if (ppoll(&ready, 1, &timeout, nullptr) <= 0) return 0;
    const ssize_t n = recv(fd_, data, capacity, MSG_DONTWAIT);
    return n > 0 ? static_cast<std::int32_t>(n) : 0;  // 对端没启动时会收到“端口不可达”，当作没有数据
}

std::unique_ptr<MB_DDF::DDS::DomainGateway> start_gateway(std::uint32_t domain, const std::string& peer_ip, std::uint16_t port) {
    auto endpoint = UdpEndpoint::open(peer_ip, port);
    const auto dds_config = MB_DDF::DDS::DDSCore::instance().configuration();
    if (!endpoint || !dds_config) return nullptr;

    MB_DDF::DDS::DomainGatewayConfig config = dds_config->gateway;  // 其余参数来自 /etc/mb_ddf/dds.ini 或默认值
    config.domain_id = domain;
    config.internal_topic_prefix = cfg::kRealtimeTopicPrefix;       // 这个前缀的 Topic 只在本机使用
    auto gateway = std::make_unique<MB_DDF::DDS::DomainGateway>(config, std::make_shared<MB_DDF::DDS::DdsGatewayLocalBus>());
    if (!gateway->add_endpoint({"udp " + peer_ip, endpoint, true}) || !gateway->start()) return nullptr;
    LOG_INFO << "gateway: domain " << domain << ", UDP port " << port << ", peer " << peer_ip;
    return gateway;
}

}  // namespace app
