# RK1 UAV 健康服务 bundle 0.1.0（系统批次 20261226-1753）

## 文档目的

记录 RK1 UAV 系统健康服务 bundle 的构建输入、安装内容和验证结果。

## 适用读者

适用于需要在 RK1 镜像中集成健康守护进程、为应用接入实时客户端库或在现场诊断健康状态的工程师。

## 主要内容

本目录中的 `rk1-uav-health-0.1.0-rk1-aarch64.tar.gz` 是 AArch64 bundle。它包含 `libRK1_UAV_Health.so`、`rk1-uav-healthd`、`rk1-healthctl`、C API 头文件、CMake package、systemd 单元和配置文件。守护进程使用 MB_DDF 1.2.0 运行时兼容库，在普通优先级采样线程中以低频发布 `uav://system/health` 和 `uav://system/fault`。

## 构建输入

- Linux SDK `rk1-sdk-20261128-0245-linux-x86_64`
- MB_DDF `mb_ddf-1.2.0-rk1-aarch64`
- CMake 3.15.7
- bundle 版本 `0.1.0`
- 协议版本 `1`

## 安装

解包后在 RK1 板上以 root 运行 `install.sh`。安装脚本写入 `/usr/libexec/rk1-uav-healthd`、`/usr/bin/rk1-healthctl`、`/usr/local/lib64/libRK1_UAV_Health.so`、`/usr/local/include/rk1`、`/etc/rk1/uav-health.conf` 和 `/etc/systemd/system/rk1-uav-health.service`，并保留 MB_DDF 1.2.0 兼容运行库。应用在普通线程注册，实时循环只调用头文件中的无锁接口。

## 验证

`validation/host-tests.txt` 记录主机协议、客户端、malformed registration、64 槽位、stale 恢复和 no-op 回退测试。`validation/cross-build.txt` 记录 AArch64 交叉编译、ELF 架构、SONAME 和 MB_DDF 依赖检查。压缩包和本目录的 SHA-256 记录在 `SHA256SUMS`。
