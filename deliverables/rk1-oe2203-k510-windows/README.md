# RK1 Windows 开发包：sysroot 包与工程模板

> **已被取代**　请改用 `rk1-oe2203-k510-windows-v2`：sysroot 包中的 MB_DDF 由 1.1.0 换为 1.2.0；更换 sysroot 包后，已有工程下一次编译时自动全部重新编译。其余内容相同。

**文档目的**　说明本目录中两个压缩包各是什么、怎样开始使用。

**适用读者**　在 Windows 上开发 RK1 应用程序的人员；工具链组、验收人员。

**所属部门（项目分工）**　工具链组维护；应用开发人员使用。

**主要内容**　组合与版本、两个压缩包、快速开始、校验、检查记录。

## 组合与版本

| 部分 | 版本 |
|---|---|
| 板子用户空间 | openEuler 22.03 LTS SP3（glibc 2.34，libstdc++ 10.3.1） |
| 内核 | Linux 5.10（sysroot 中的内核头文件与之一致） |
| 编译器 | Arm GNU Toolchain 11.3.rel1 aarch64-none-linux-gnu（Windows 上另行安装，本目录不含） |

## 两个压缩包

| 文件 | 内容 |
|---|---|
| `rk1-sysroot-oe2203sp3-k5.10.zip` | **sysroot 包**：板子的头文件和库、CMake 工具链文件、自检、程序检查工具、Ninja、板上调试服务程序。每台电脑安装一次。说明见包内 `README.md` |
| `rk1-app-template.zip` | **工程模板**：`config\*.psd1` 与 `*.cmake` 配置、`build.bat`/`debug.bat`、CMake 工程、VS Code 设置。每个新工程复制一份。说明见包内 `README.md` |

## 快速开始

1. 解压 `rk1-sysroot-oe2203sp3-k5.10.zip` 到 `D:\tc\`，双击 `D:\tc\rk1-sysroot\setup.cmd`，再双击 `selftest.cmd`，看到“自检通过”；
2. 解压 `rk1-app-template.zip`，把 `rk1-app-template` 复制为自己的工程（如 `D:\work\myapp`），按需编辑 `config\project.config.psd1`；
3. 在工程目录运行 `build.bat debug` 编译，`debug.bat run` 传到板子运行，或用 VS Code 打开工程按 F5 调试。

## 校验

`SHA256SUMS` 列出两个压缩包的 SHA-256。在 PowerShell 中核对：`Get-FileHash rk1-sysroot-oe2203sp3-k5.10.zip`。

## 检查记录

交付前做过的检查、结果和尚需在 Windows 电脑上确认的部分，见 `validation\README.md`。
