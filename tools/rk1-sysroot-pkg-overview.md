# RK1 Windows 开发包：sysroot 包与工程模板

**文档目的**　说明本目录中两个压缩包各是什么、怎样开始使用。

**适用读者**　在 Windows 上开发 RK1 应用程序的人员；工具链组、验收人员。

**主要内容**　组合与版本、两个压缩包、快速开始、更换旧版本、校验、检查记录。

> 与 `rk1-oe2203-k510-windows-v2` 相比，sysroot 包中的 MB_DDF 由 1.2.0 换成 1.2.2：Topic 的写锁带优先级继承；按顺序读取时，返回 0 表示没有更新的消息。脚本、板子的头文件和库都相同。

## 组合与版本

| 部分 | 版本 |
|---|---|
| 板子用户空间 | openEuler 22.03 LTS SP3（glibc 2.34，libstdc++ 10.3.1） |
| 内核 | Linux 5.10（sysroot 中的内核头文件与之一致） |
| 编译器 | Arm GNU Toolchain 11.3.rel1 aarch64-none-linux-gnu（Windows 上另行安装，本目录不含） |
| MB_DDF | 1.2.2（共享内存布局 `0x5004`） |

## 两个压缩包

| 文件 | 内容 |
|---|---|
| `rk1-sysroot-oe2203sp3-k5.10.zip` | **sysroot 包**：板子的头文件和库、CMake 工具链文件、自检、程序检查工具、Ninja、板上调试服务程序。每台电脑安装一次。说明见包内 `README.md` |
| `rk1-app-template.zip` | **工程模板**：`config\*.psd1` 与 `*.cmake` 配置、`build.bat`/`debug.bat`、CMake 工程、VS Code 设置。每个新工程复制一份。说明见包内 `README.md` |

## 快速开始

1. 解压 `rk1-sysroot-oe2203sp3-k5.10.zip` 到 `D:\tc\`，双击 `D:\tc\rk1-sysroot\setup.cmd`，再双击 `selftest.cmd`，看到“自检通过”；
2. 解压 `rk1-app-template.zip`，把 `rk1-app-template` 复制为自己的工程（如 `D:\work\myapp`），按需编辑 `config\project.config.psd1`；
3. 在工程目录运行 `build.bat debug` 编译，`debug.bat run` 传到板子运行，或用 VS Code 打开工程按 F5 调试。

## 更换旧版本

1. 关掉 VS Code，删掉原来的 `rk1-sysroot` 文件夹，把这一版解压到同一位置，再运行 `setup.cmd` 和 `selftest.cmd`。已有的工程不用改，下一次编译时会自动全部重新编译一次。
2. 用到 MB_DDF 的程序：先在板子上停掉它们，用 `mb_ddf-1.2.2-rk1-aarch64` 包中的 `install.sh` 安装 1.2.2（程序自带 `lib/libMB_DDF.so.1` 的不用装），再重启板子，或者删除 `/dev/shm/MB_DDF_V2_SHM` 和 `/dev/shm/sem.MB_DDF_V2_SHM_sem`。写锁的种类保存在共享内存里，重新创建之后优先级继承才生效。
   - 从 1.2.0 升级：两个版本可以混用，程序可以逐个换；
   - 从 1.1.0 升级：两个版本不能共用同一段共享内存，同一块板子上互相通信的程序要一起换。

## 校验

`SHA256SUMS` 列出两个压缩包的 SHA-256。在 PowerShell 中核对：`Get-FileHash rk1-sysroot-oe2203sp3-k5.10.zip`。

## 检查记录

交付前做过的检查、结果和尚需在 Windows 电脑上确认的部分，见 `validation\README.md`。
