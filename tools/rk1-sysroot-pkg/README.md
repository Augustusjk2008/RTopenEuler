# RK1 sysroot 包（openEuler 22.03 LTS SP3、Linux 5.10，配合 Arm GNU Toolchain 11.3.rel1）

**文档目的**　说明这个包是什么、怎样安装和检查，以及用它编出的程序为什么能在 RK1 上运行。

**适用读者**　在 Windows 上开发 RK1 应用程序的人员。会解压文件、双击运行脚本即可。

**主要内容**　这是什么、安装、自检、包内文件、怎样使用、注意事项、来源。

## 1. 这是什么

编译器（Arm GNU Toolchain 11.3.rel1）自带的 C 库和 C++ 库比板子上的新（glibc 2.35、`GLIBCXX_3.4.29`，板子上是 glibc 2.34、`GLIBCXX_3.4.28`），直接用它编出的程序可能在板子上报“找不到版本”。本包提供板子系统自己的头文件和库（sysroot），并让编译器改用它们。本包**不含编译器**。

| 组成 | 版本 |
|---|---|
| 用户空间（C 库、C++ 库等） | openEuler 22.03 LTS SP3：glibc 2.34，libstdc++ 10.3.1（`GLIBCXX_3.4.28`） |
| 内核头文件（`linux/`、`asm/` 等） | Linux 5.10（openEuler 22.03 LTS SP3 官方 `kernel-headers` 软件包），与板子的内核一致 |
| MB_DDF | 1.2.1（`sysroot\usr\local`） |
| 配套编译器 | Arm GNU Toolchain 11.3.rel1 aarch64-none-linux-gnu（另行安装，从 PATH 找到） |

## 2. 安装

1. 把压缩包解压到**路径中没有空格、也没有中文**的位置，例如 `D:\tc\`，得到 `D:\tc\rk1-sysroot\`。
2. 双击 `setup.cmd`：检查路径和编译器，生成命令行用的选项文件，并设置用户环境变量 `RK1_SYSROOT`（工程模板据此找到本包）。最后显示“设置完成”即可。
3. 双击 `selftest.cmd`：用命令行和 CMake 两种方式编译 `tests\` 中的程序并逐个检查，最后应显示“自检通过”。

已经打开的 VS Code 和命令窗口要关掉重开，才能看到新设置的环境变量。以后移动了这个文件夹，重新运行一次 `setup.cmd`。

**更换旧版本**：关掉 VS Code，删掉原来的 `rk1-sysroot` 文件夹，把这一版解压到同一位置，再运行 `setup.cmd` 和 `selftest.cmd`。不要直接覆盖解压，否则旧版本的文件会留下来。更换之后，已有的工程在下一次编译时会自动全部重新编译一次。

## 3. 包内文件

| 文件或目录 | 作用 |
|---|---|
| `sysroot\` | 板子的头文件和库 |
| `rk1-toolchain.cmake` | CMake 工具链文件：从 PATH 找到 Arm 编译器，并让它使用 `sysroot\`。工程模板的 `build.ps1` 自动使用它 |
| `rk1-c.rsp`、`rk1-cxx.rsp` | 不用 CMake 时的编译选项文件（由 `setup.cmd` 生成） |
| `tools\check-binary.cmd` | 检查程序或库能否在板子上运行 |
| `tools\ninja.exe` | 编译工具 Ninja 1.13.2 |
| `board\gdbserver` | 板子上的调试服务程序（GNU GDB 12.1，按板子的库编译），工程模板调试时自动传到板子 |
| `board-abi.txt`、`board-libs.txt` | 板子上各个库提供的版本、全部库的文件名，供 `check-binary` 使用 |
| `setup.cmd`、`selftest.cmd`、`env.cmd`/`env.ps1` | 安装设置、自检、为命令窗口设置环境 |
| `manifest.json` | 版本、输入文件的校验值和为适应 Windows 做的改动 |

## 4. 怎样使用

**推荐：用 RK1 工程模板**（`rk1-app-template`）。它的 `build.bat`、`debug.bat` 自动使用本包，不需要手写任何编译选项。

**命令行**（在 PowerShell 中先执行 `. D:\tc\rk1-sysroot\env.ps1`；`cmd` 窗口用 `call D:\tc\rk1-sysroot\env.cmd`）：

```powershell
aarch64-none-linux-gnu-gcc "@$env:RK1_SYSROOT\rk1-c.rsp" -O2 hello.c -o hello
aarch64-none-linux-gnu-g++ "@$env:RK1_SYSROOT\rk1-cxx.rsp" -std=c++17 -O2 -pthread app.cpp -o app
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE="$env:RK1_SYSROOT\rk1-toolchain.cmake"
```

`@...rsp` 一项必须写上，它让编译器使用板子的头文件和库。

**检查程序**：`tools\check-binary.cmd 程序或库 ...`。它检查是不是 64 位 ARM 程序、程序加载器是否正确、要求的每个库版本板子上是否都有、用到的库板子上有没有、库搜索路径里有没有误带电脑上的路径。显示“通过”的可以放到板子上运行。

## 5. 注意事项

- **必须经过本包编译。** 不经 `rk1-toolchain.cmake` 或 `@rk1-*.rsp` 直接调用编译器，会用到编译器自带的新版库。拿不准时用 `check-binary` 检查。
- **板子的 C++ 库是 GCC 10 的版本。** C++20 的语言特性都能用；少数 GCC 11 之后加入的库功能没有，例如 `std::bit_cast`、`<latch>`、`<barrier>`、`<semaphore>`、`<source_location>`、`<format>`。用到时编译会报错，不会在板子上出问题。
- **以前用 Arm 工具链默认设置编出的库要重新编译**，例如 MB_DDF_v2 2.0.4 的 `libMB_DDF_v2.so` 需要 `GLIBCXX_3.4.29`，在本系统上无法加载。
- **MB_DDF**：编译时已包含；板子上要先安装同一版本的 MB_DDF（`mb_ddf-1.2.1-rk1-aarch64` 包中的 `install.sh`），然后重启板子，让共享内存由新的库重新创建：写锁的优先级继承从这时起生效。1.2.1 与 1.2.0 可以混用；与 1.1.0 的共享内存格式不同，从 1.1.0 升级时，同一块板子上所有使用 MB_DDF 的程序要一起换用 1.2.1 的库。
- **几个只差大小写的网络过滤头文件不在包内**：Windows 不区分文件名大小写，Linux 头文件中有几对只差大小写的文件（如 `xt_DSCP.h` 和 `xt_dscp.h`），本包保留小写的一个，清单见 `manifest.json`。普通应用不会用到。

## 6. 来源

| 内容 | 来源 |
|---|---|
| `sysroot\usr\` | 1.0 基线的 Linux SDK `rk1-sdk-20261128-0245`：openEuler 22.03 LTS SP3 官方签名软件包。为适应 Windows：符号链接改为文件副本；`libc.so` 中的绝对路径改为文件名；去掉只差大小写的头文件；程序加载器另复制到 `usr\lib64\` 和 `lib\` |
| `sysroot\usr\local\` | MB_DDF 1.2.1（`mb_ddf-1.2.1-rk1-aarch64.tar.gz`） |
| `board\gdbserver` | GNU GDB 12.1 官方源码（已核对 GNU 签名），用 22.03 LTS SP3 的 Linux SDK 编译，GPLv3+，见 `board\README.txt` |
| `tools\ninja.exe` | Ninja 1.13.2 官方发布（Apache 2.0，见 `tools\ninja-COPYING.txt`） |

维护人员重新生成本包和工程模板：在项目仓库根目录运行 `python3 tools/build_rk1_sysroot_pkg.py <新目录>`（Linux 电脑）。所用输入文件的校验值在脚本和 `manifest.json` 中；原件在 `tools/rk1-sysroot-pkg/`、`tools/rk1-app-template/`。
