# 20261226-1753-win2 验证记录

## 文档目的

记录 Windows sysroot 的 UAV health 文件检查。

## 适用读者

发布维护人员和 Windows 包验收人员。

## 主要内容

检查协议头、PowerShell BOM、manifest 和三个 ZIP 的读回。

sysroot 使用 MB_DDF 1.2.0 的 v2 基础包，UAV health 实时客户端库仍由 Linux SDK 和板上 bundle 提供。
