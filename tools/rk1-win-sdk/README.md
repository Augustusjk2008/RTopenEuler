# rk1-irtos-1.0 Windows 工具链包

**文档目的**　说明怎样在 Windows 电脑上，用已经安装的 Arm GNU Toolchain 11.3.rel1 编译能在 RK1（智能实时操作系统 1.0）上运行的 C/C++ 程序，把程序传到板子上运行，以及在 VS Code 中远程调试。

**适用读者**　在 Windows 上开发 RK1 应用程序的人员。会解压文件、在命令窗口里输入命令即可，不需要 Linux 知识。

**所属部门（项目分工）**　工具链组维护本工具链包；应用开发人员使用；系统集成与验收组用自检结果核对。

**主要内容**　这是什么、安装、在 VS Code 中使用、远程调试、命令行使用、传到板子上运行、检查程序、注意事项、包内文件与来源。

## 1. 这是什么

编译器负责把源码变成程序；程序在板子上运行时，还要用到板子系统里的 C 库和 C++ 库。你电脑上的 Arm GNU Toolchain 11.3.rel1 自带的库比板子上的新（glibc 2.35、C++ 库 GLIBCXX_3.4.29，板子上是 glibc 2.34、GLIBCXX_3.4.28），直接用它编出的程序可能在板子上报“找不到版本”而无法运行。

本工具链包**不含编译器**，它提供：

| 内容 | 作用 |
|---|---|
| `sysroot\` | 板子系统的头文件和库，与 1.0 镜像中的版本完全相同（openEuler 22.03 LTS SP3），另含 MB_DDF 1.1.0 |
| `rk1-toolchain.cmake` | CMake 工具链文件：自动从 PATH 找到 Arm 编译器，并让它改用 `sysroot\` 中板子的头文件和库 |
| `rk1-c.rsp`、`rk1-cxx.rsp` | 不用 CMake 时的编译选项文件（由 `setup.cmd` 生成） |
| `examples\` | `app`（新工程骨架）、`hello`（C 和 C++）、`mbddf`（MB_DDF 收发消息），都带 CMake 预设和 VS Code 的编译、部署、调试设置 |
| `tools\` | `ninja.exe`（编译工具）、`check-binary.cmd`（检查程序能否在板子上运行）、`deploy.cmd`（传到板子并运行）、`debug.cmd`（在板子上启动调试服务）、`ssh-key.cmd`（设置免密登录） |
| `board\gdbserver` | 板子上的调试服务程序（GNU GDB 12.1，按板子的库编译，由 `debug.cmd` 自动传到板子） |
| `setup.cmd`、`selftest.cmd` | 安装设置、自检 |

## 2. 安装

需要：Windows 10 或 11；已安装 Arm GNU Toolchain 11.3.rel1（aarch64-none-linux-gnu），并且它的安装目录（例如 `D:\Program Files (x86)\Arm GNU Toolchain aarch64-none-linux-gnu\11.3 rel1`）或其中的 `bin` 目录已加入 PATH 环境变量；用 CMake 时需要 CMake 3.21 或更新版本。

1. 把压缩包解压到一个**路径中没有空格、也没有中文**的位置，例如 `D:\tc\`，得到 `D:\tc\rk1-irtos-1.0\`。
2. 双击 `D:\tc\rk1-irtos-1.0\setup.cmd`。它检查路径、编译器和调试器，生成编译选项文件，并设置用户环境变量 `RK1_IRTOS_SDK`、`RK1_IRTOS_SYSROOT`、`RK1_ARM_GDB`。最后显示“设置完成”即可。
3. 双击 `selftest.cmd`。它用命令行和 CMake 两种方式编译全部示例并逐个检查，最后应显示“自检通过”。
4. 已经打开的 VS Code 和命令窗口要关掉重开，才能看到新设置的环境变量。

以后如果移动了这个文件夹，重新运行一次 `setup.cmd`。

## 3. 在 VS Code 中使用

需要 VS Code 扩展 CMake Tools 和 C/C++（打开示例时 VS Code 会提示安装）。

1. 新工程：把 `examples\app` 复制到自己的工作目录（例如 `D:\work\myapp`），用 VS Code 打开这个文件夹。源码放在 `src\` 下，新增的 `.c`、`.cpp` 文件会自动加入编译；自己的预编译库放在 `libs\`（见 `libs\README.md`）。
2. 状态栏选择配置预设：**RK1 Release (aarch64)** 用于发布和测试，**RK1 Debug (aarch64)** 用于调试。按 F7 编译，程序分别在 `build\rk1\`、`build\rk1-debug\` 下（板子上的程序没有 `.exe` 后缀）。
3. 按 Ctrl+Shift+P，输入“运行任务”（Tasks: Run Task），可以选：
   - **RK1: 检查程序能否在板子上运行**
   - **RK1: 部署到板子**：传到板子的 `/data/app/`
   - **RK1: 部署并运行 app**：传过去并运行，结果显示在终端里

板子地址、板上目录和调试端口在工程的 `.vscode\settings.json` 中（`rk1.board`、`rk1.remoteDir`、`rk1.gdbPort`），每个工程可以不同。

使用 MB_DDF 时，在 `CMakeLists.txt` 末尾去掉两行注释（`find_package(MB_DDF ...)` 和 `target_link_libraries(... MB_DDF::MB_DDF)`），参照 `examples\mbddf`。

## 4. 远程调试

在 VS Code 中打开工程后按 **F5**（调试配置“RK1: 远程调试 …”）。它会依次：编译 Debug 版本；把程序和 `gdbserver` 传到板子；在板子上启动 `gdbserver`；用 Arm 工具链的 `gdb.exe` 连上去，停在 `main` 的第一行。之后可以设断点、单步、看变量。程序的输出显示在 VS Code 的终端面板里。

- 调试使用的是板子系统自带的库（与 1.0 镜像相同），调试器能看到 C 库、C++ 库中的调用栈。
- 实时程序常用的信号（SIGUSR1、SIGUSR2 和第 34–36 号实时信号）设为不打断调试，直接交给程序处理。
- 不用 VS Code 时：`tools\debug.cmd build\rk1-debug\app` 在板子上启动调试服务；再运行 `aarch64-none-linux-gnu-gdb build\rk1-debug\app`，在其中依次输入 `set sysroot D:/tc/rk1-irtos-1.0/sysroot`（本包的 `sysroot` 目录，用正斜杠）和 `target remote 192.168.137.100:2345`。

`board\gdbserver` 是用 GNU GDB 12.1 官方源码、按板子自己的库编译的。另外两个现成的 `gdbserver` 都不能用：Arm 工具链自带的需要更新的 C++ 库（GLIBCXX_3.4.29），在板子上启动不了；openEuler 22.03 LTS SP3 软件源里的 11.1 版在本内核上一连接调试器就退出（“Unknown register tag_ctl requested”，GDB 11.2 才修复）。

## 5. 命令行使用

在 PowerShell 中（`cmd` 窗口用 `call D:\tc\rk1-irtos-1.0\env.cmd`）：

```powershell
. D:\tc\rk1-irtos-1.0\env.ps1
aarch64-none-linux-gnu-gcc "@$env:RK1_IRTOS_SDK\rk1-c.rsp" -O2 hello.c -o hello
aarch64-none-linux-gnu-g++ "@$env:RK1_IRTOS_SDK\rk1-cxx.rsp" -std=c++17 -O2 -pthread app.cpp -o app
aarch64-none-linux-gnu-g++ "@$env:RK1_IRTOS_SDK\rk1-cxx.rsp" -std=c++17 -O2 -pthread demo.cpp -lMB_DDF -o demo
```

`@...rsp` 一项必须写上，它让编译器使用板子的头文件和库。用 CMake：

```powershell
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE="$env:RK1_IRTOS_SDK\rk1-toolchain.cmake"
cmake --build build
```

原来用 MinGW 的 `mingw32-make` 也可以：把 `-G Ninja` 换成 `-G "MinGW Makefiles"`。

## 6. 传到板子上运行

板子的调试网口（面板 NET1）出厂地址是 `192.168.137.100`。把电脑网口设为同一网段（例如 `192.168.137.1`），用网线直连。

1. **只需一次**：运行 `tools\ssh-key.cmd`，按提示输入一次板子的 root 密码。之后传文件、运行和调试都不用再输密码。
2. 传文件并运行：

   ```powershell
   D:\tc\rk1-irtos-1.0\tools\deploy.cmd -Run build\rk1\app
   ```

   不加 `-Run` 只上传。默认传到板子的 `/data/app/`，可用 `-Dest /data/其他目录` 修改；板子地址不同时加 `-Board 地址`，或设置环境变量 `RK1_BOARD`。程序还在板子上运行时也可以直接覆盖（先传成临时文件，再换名）。加 `-SyncTime` 会先把板子的时间设成电脑的时间，便于看日志。

板子重新烧写后，主机指纹会变，连接时报 “REMOTE HOST IDENTIFICATION HAS CHANGED”：运行 `tools\ssh-key.cmd -ResetHostKey`，按提示输入一次密码即可。

## 7. 检查程序能否在板子上运行

```powershell
D:\tc\rk1-irtos-1.0\tools\check-binary.cmd build\rk1\app libs\lib\libxxx.so
```

它逐个检查：是不是 64 位 ARM 程序；程序加载器是否为板子上的 `/lib/ld-linux-aarch64.so.1`；程序要求的每个库版本（如 `GLIBC_2.34`、`GLIBCXX_3.4.28`）在板子的库里是否存在；用到的库板子上有没有；库搜索路径里有没有误带电脑上的路径。显示“通过”的程序可以放到板子上运行。别人提供的预编译库，也先用它检查一遍。

## 8. 注意事项

- **必须使用本包的设置编译。** 不经 `rk1-toolchain.cmake` 或 `@rk1-*.rsp` 直接调用编译器，会用到编译器自带的新版库，程序可能在板子上无法运行。拿不准时用第 7 节检查。
- **以前用 Arm 工具链默认设置编出的库要重新编译。** 例如 MB_DDF_v2 2.0.4 的 `libMB_DDF_v2.so` 需要 `GLIBCXX_3.4.29`，在本系统上无法加载；它的 `.a` 与板子的 C++ 库链接时报 `undefined reference to std::__throw_bad_array_new_length()`。用本工具链包重新编译源码即可。
- **板子的 C++ 库是 GCC 10 的版本**：C++20 的语言特性都能用；少数 GCC 11 之后才加入的库功能没有，例如 `std::bit_cast`（可用 `__builtin_bit_cast`，见 `examples\app\src\main.cpp`）、`<latch>`、`<barrier>`、`<semaphore>`、`<source_location>`、`<format>`。用到时编译会报错，不会在板子上出问题。
- **MB_DDF**：编译时已包含。运行前要在板子上安装 MB_DDF（`mb_ddf-1.1.0-rk1-aarch64` 包中的 `install.sh`），或把 `libMB_DDF.so.1` 放在程序旁边并设置 `LD_LIBRARY_PATH`。
- **板子上没有 `libatomic`**：极少数程序（例如对 16 字节结构体做原子操作）会用到它，这类程序需要改写或自带该库。
- **8 个网络过滤头文件不在包内**：Windows 不区分文件名大小写，Linux 头文件中有 8 对只差大小写的文件（如 `xt_DSCP.h` 和 `xt_dscp.h`），本包保留小写的一个，清单见 `manifest.json`。普通应用不会用到。
- **内核驱动（`.ko`）不能在 Windows 上编译**，需要在 Linux 构建机上用 1.0 的内核源码编译。
- 传到板子上运行的脚本要用 LF 换行；示例的 VS Code 设置已把新文件默认设为 LF。
- 杀毒软件实时扫描会明显拖慢编译，可以把工具链包、编译器和工程目录加入排除项。

## 9. 包内文件与来源

| 内容 | 来源 |
|---|---|
| `sysroot\usr\`、`sysroot\lib\` | 与 1.0 基线的 Linux SDK `rk1-sdk-20261128-0245`（sdk2）相同：openEuler 22.03 LTS SP3 官方签名软件包中的头文件和库。为适应 Windows：符号链接改为文件副本；`libc.so` 中的绝对路径改为文件名；去掉 8 个只差大小写的头文件；程序加载器 `ld-linux-aarch64.so.1` 另复制到 `usr\lib64\` 和 `lib\`（供链接器和调试器查找） |
| `sysroot\usr\local\` | MB_DDF 1.1.0 的头文件、库和 CMake 包（来自 `mb_ddf-1.1.0-rk1-aarch64.tar.gz`） |
| `board\gdbserver` | GNU GDB 12.1 官方源码 `gdb-12.1.tar.xz`（已核对 GNU 签名），用 1.0 Linux SDK 编译，GPLv3+；编译选项和源码位置见 `board\README.txt` |
| `board-abi.txt` | 板子各个库提供的版本（从上述库中读出），供 `check-binary` 使用 |
| `board-libs.txt` | 1.0 镜像中全部共享库的文件名 |
| `tools\ninja.exe` | Ninja 1.13.2 官方发布（Apache 2.0 许可，见 `tools\ninja-COPYING.txt`） |
| `manifest.json` | 本包的版本、输入文件的校验值和改动清单 |

维护人员重新生成本包：在项目仓库根目录运行 `python3 tools/build_rk1_win_sdk.py <新目录>`（Linux 电脑）。它从 1.0 基线中的 SDK、MB_DDF 包和根文件系统映像，以及 Ninja 发布包和 GNU GDB 12.1 源码生成本包（`gdbserver` 在这一步编译），所用输入文件的校验值在脚本和 `manifest.json` 中；脚本、示例和本说明的原件在 `tools/rk1-win-sdk/`。

## 变更记录

- 2026-12-08　加入远程调试（F5、`debug.cmd`、板上 `gdbserver`）、新工程骨架 `examples\app`（自动收集源码、`libs\` 预编译库）、Debug 预设和每个工程的板子设置；部署改为先传临时文件再换名，可选同步板子时间；`ssh-key.cmd -ResetHostKey`；补充 C++ 库版本和旧预编译库的说明。
- 2026-12-08　首版。
