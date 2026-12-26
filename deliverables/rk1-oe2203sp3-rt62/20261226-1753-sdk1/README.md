# RK1 Linux SDK 20261226-1753

## 文档目的

记录集成 UAV health 客户端接口的 Linux 交叉编译 SDK。

## 适用读者

适用于在 x86-64 Linux 上为 RK1 编译 C、C++ 和健康客户端应用的开发者。

## 主要内容

SDK 基于 20261128-0245 的 openEuler SP3 工具链，新增 `rk1/uav_health.h`、协议头、`libRK1_UAV_Health.so` 和 CMake package，客户端库版本为 0.1.0，目标板上的 MB_DDF 运行时保持 1.2.0 兼容。
