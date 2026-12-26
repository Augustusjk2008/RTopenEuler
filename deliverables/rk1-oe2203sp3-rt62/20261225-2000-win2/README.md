# RK1 Windows 开发包 20261225-2000-win2

**文档目的**　为 irtos-1.2.1-beta 提供使用 MB_DDF 1.2.0 的 Windows sysroot 与工程模板，并记录其来源和校验。

**适用读者**　在 Windows 上开发 RK1 应用和维护发布包的人员。

**主要内容**　包内容、MB_DDF 版本、来源、校验和验证。

本包用于 irtos-1.2.1-beta。内核镜像来自 `20261225-2000`，Windows 开发包沿用 MB_DDF 1.2.0 的 sysroot、基础模板和综合模板。已修正 sysroot 内部继承的版本标识，已发布的 v2 与 fulltpl2 文件保持不变。

| 文件 | 内容 |
|---|---|
| `rk1-sysroot-oe2203sp3-k5.10.zip` | MB_DDF 1.2.0、板端头文件与库、CMake 工具链、自检、Ninja、gdbserver |
| `rk1-app-template.zip` | 基础工程模板 |
| `rk1-app-template-full.zip` | 综合工程模板 |
| `SHA256SUMS` | 本目录文件校验 |

完整的 v2 和 fulltpl2 验证记录分别在 `deliverables/rk1-oe2203-k510-windows-v2/validation/` 与 `deliverables/rk1-oe2203-k510-windows-fulltpl2/validation/`。
