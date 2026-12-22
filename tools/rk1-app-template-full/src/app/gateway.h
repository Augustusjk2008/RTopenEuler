// 可选：把 Topic 通过 UDP 接到另一块板子（或电脑）上的 MB_DDF。运行 "rk1_app run 0 gateway 域号 对端IP 端口" 时启用。
//
// 网关把本机新发布的消息发给对端，对端发来的消息在本机重新发布，两边用同样的 Topic 名收发即可。
// 两边的域号必须不同。rt:// 开头的 Topic 留在本机：1 kHz 的数据不适合过网，网关的普通线程也不能等在上面。
#pragma once

#include "MB_DDF/DDS/ExternalEndpoint.h"
#include "MB_DDF/DDS/Gateway/DomainGateway.h"

#include <cstdint>
#include <memory>
#include <string>

namespace app {

// 自定义链路只要实现 ExternalEndpoint 的几个函数：发一帧、限时收一帧、报告最大帧长。
// 串口、CAN 也可以照此写，流式链路要自己分帧。
class UdpEndpoint : public MB_DDF::DDS::ExternalEndpoint {
public:
    // 本机和对端用同一个端口号。失败返回空指针
    static std::shared_ptr<UdpEndpoint> open(const std::string& peer_ip, std::uint16_t port);
    ~UdpEndpoint() override;

    bool send(const std::uint8_t* data, std::size_t size) override;
    std::int32_t receive(std::uint8_t* data, std::size_t capacity) override { return receive(data, capacity, 0); }
    std::int32_t receive(std::uint8_t* data, std::size_t capacity, std::uint32_t timeout_us) override;
    std::size_t mtu() const override { return 1472; }  // 以太网一帧装得下的 UDP 数据，网关不拆包

private:
    explicit UdpEndpoint(int fd) : fd_(fd) {}
    int fd_;
};

std::unique_ptr<MB_DDF::DDS::DomainGateway> start_gateway(std::uint32_t domain, const std::string& peer_ip, std::uint16_t port);

}  // namespace app
