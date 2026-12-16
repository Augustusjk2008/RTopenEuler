# RK1 sysroot 包与工程模板的检查记录

**文档目的**　记录交付前对 `rk1-sysroot-oe2203sp3-k5.10.zip` 和 `rk1-app-template.zip`（2026-12-08）做过哪些检查、结果如何，以及哪些还要在 Windows 电脑上确认。

**适用读者**　工具链组、系统集成与验收组。

**所属部门（项目分工）**　工具链组完成以下检查；首次在 Windows 电脑上使用的人员运行 sysroot 包的 `selftest.cmd`，并用模板试一次编译、`debug.bat run` 和 F5，反馈结果。

**主要内容**　检查方法、结果、检查中发现并已处理的问题、未覆盖的部分、文件。

## 1. 检查方法

- **Windows 版工具在 Wine 中运行**：Arm GNU Toolchain 11.3.rel1 的 `gcc.exe`、`g++.exe`、`gdb.exe`，CMake 4.5.1 的 `cmake.exe`，sysroot 包的 `ninja.exe`，以及一个 Windows 版 GNU make（改名为 `mingw32-make.exe`，代替 Qt 的同名程序）。目录布局与使用者电脑一致：编译器在 `D:\Program Files (x86)\Arm GNU Toolchain aarch64-none-linux-gnu\11.3 rel1`，PATH 中只有安装目录；sysroot 包在 `D:\tc\rk1-sysroot`；工程在 `D:\work\proj`。
- **PowerShell 7.7（Linux 版）运行全部脚本**：sysroot 包的 setup、selftest，模板的 `build.ps1`、`debug.ps1`。编译器用同一版本的 Linux 版（目标配置与 Windows 版相同，`toolchain-equivalence.txt`）。8 个 `.ps1` 都通过语法解析，只用 Windows PowerShell 5.1 也支持的写法。
- **QEMU 中的 1.0 镜像**（内核 5.10、openEuler 22.03 LTS SP3 根文件系统）：运行编出的程序；模板的 `debug.ps1` 通过 SSH 部署、运行、启动 gdbserver；Windows 版 `gdb.exe` 用模板生成的 `launch.json` 中的命令调试。
- 测试工程由模板生成，并加上：打开 MB_DDF；`libs\lib` 中放一个共享库（`libtwice.so`，SONAME 为 `libtwice.so.1`）；`config\user-includes.cmake` 加一个头文件目录。

## 2. 结果

| 检查 | 结果 |
|---|---|
| sysroot 包 `setup`：PATH 中只有编译器安装目录时找到编译器和调试器，生成选项文件 | 通过（`linux-sysroot-selftest.log`） |
| sysroot 包 `selftest`：命令行和 CMake + Ninja 两种方式，共 9 个程序（含 C++20、MB_DDF、内核头文件测试）全部通过 `check-binary` | 通过（`linux-sysroot-selftest.log`） |
| 内核头文件：沿用 22.03 LTS SP3 Linux SDK 中的 `kernel-headers-5.10.0-182`（签名有效），与板子的 5.10 内核一致；`linux/version.h` 为 5.10.0，构建脚本对此做了检查 | 通过（`kernel-headers.txt`） |
| 模板配置：共用/本机配置合并；优先级 命令行 > 环境变量 > 本机 > 共用；原 MB_DDF_v2 模板的 `project.config.psd1` 直接可用；不带 BOM 的 UTF-8 与 GBK（中文 Windows）配置文件都能读；写错的项名、不合规的目录/端口/开关、配置中写命令都被拒绝并指出是哪一项 | 通过（`config-handling.txt`） |
| 模板 `build.ps1 debug`、`release`（Linux）：MB_DDF、`libs\` 中的库和额外头文件目录生效；每次编译后自动检查通过；Release 去掉符号；程序库搜索路径只有 `$ORIGIN/lib` | 通过（`linux-template-build.log`） |
| Windows 版工具（Wine）按 `build.ps1` 的方式编译模板工程：Ninja 的 Debug、Release，`mingw32-make` 的 Debug（“MinGW Makefiles”）；`gcc.exe` 加选项文件编译内核头文件测试；sysroot 包的自检工程 | 8 项通过（`wine-windows-tools.log`） |
| 上述 Windows 编出的 9 个程序和 1 个库全部通过 `check-binary`；三种方式编出的程序库搜索路径都是 `$ORIGIN/lib` | 通过（`wine-check-binary.log`） |
| Windows 编出的程序在 1.0 镜像上运行：C、C++17、C++20、MB_DDF（3/3 条）、内核头文件（5.10）测试；Release 工程程序从 `$ORIGIN/lib` 加载工程库 | 通过（`qemu-board-test.json`） |
| `debug.ps1 -Run -ProgramArgs "one two"`，第一次连接：设置免密登录（密码输入一次）、对时（与本机相差 1 秒以内）、上传程序和 `libs\lib` 中的库（按 SONAME 命名）、运行并带回输出和退出码；2 个参数、MB_DDF 3/3、工程库都正确 | 通过（`qemu-debug-run.txt`） |
| 结束上次留下的进程：同一程序文件的两个实例（其中一个的文件已被替换）都被结束；另一目录下同名程序不受影响 | 通过（`qemu-debug-background.txt`） |
| `debug.ps1` 后台启动 gdbserver，Windows 版 `gdb.exe` 用 `launch.json` 中的命令连接：停在 `main`，看局部变量；程序加载器、C/C++ 库、MB_DDF、工程库都带符号，无“找不到库符号”警告；程序正常结束 | 通过（`qemu-gdb-background.txt`） |
| `debug.ps1 -ForegroundGdbserver`（VS Code F5 任务的用法）：第一行是 VS Code 等待的 `[rk1-debug] starting`，出现 `Listening on port`；程序输出显示在本机；调试器断开后会话结束；板上不留 gdbserver | 通过（`qemu-debug-foreground.txt`） |
| 运行期间 1.0 镜像的内核日志 | 无内核错误 |
| `board\gdbserver` 与上一版工具链包相同（GNU GDB 12.1，SHA-256 `caa51f05…`） | 见 `gdbserver-build.txt` |
| 模板使用的 SSH/SFTP 命令形式（`sftp -b` 先传临时文件再换名、`ssh -tt`、`ssh-keygen -R`）已用 Windows 自带的 OpenSSH 8.1、9.5 验证；原模板的 `scp` 方式在 Windows 10 的 8.1 上失败 | 见 `windows-openssh-test.json`、`windows-scp-test.json`（上一版的检查，命令相同） |
| 重新构建：同样的输入构建两次，两个压缩包都逐字节相同 | 通过 |

## 3. 检查中发现并已处理的问题

- **在代码中 `#define RK1_USE_MB_DDF` 时找不到 MB_DDF 头文件（2026-12-08，使用者反馈）**：MB_DDF 的开关在 `config\user-libraries.cmake`，代码中的 `#define` 不会让 CMake 加入 MB_DDF。模板现在由 CMake 为代码定义单独的 `RK1_MB_DDF_ENABLED`，代码中只写 `#define RK1_USE_MB_DDF` 时编译直接报出该怎么改；开关与 `#define` 同时存在也能正常编译（Release 的 `-Werror` 下不会出现宏重复定义）。三种情形均已验证。
- **`libs\lib` 为空时部署失败（2026-12-08 在真实 Windows 电脑上发现）**：列出工程库的函数把结果多包了一层，`libs\lib` 为空或不存在时被当成“1 个库”，上传时报“无法将参数绑定到参数‘LiteralPath’，因为该参数是空值”。原来的测试工程都带一个库，恰好不受影响。已修正 `tools\Rk1Project.ps1`；单元测试覆盖没有目录、空目录、1 个、2 个、两个文件同一 SONAME 五种情形；QEMU 中重新验证：新建模板工程（无库）第一次 `debug.ps1 -Run` 与启动 gdbserver、两个库的工程 `-Run` 均通过（`qemu-libs-regression.json`）。
- **CMake 最低版本（2026-12-16，使用者反馈 3.15 可用）**：模板和 sysroot 包自检原来要求 CMake 3.16，文档写的是 3.21，都不是实际需要。模板与工具链文件用到的最新功能是 `cmake -S/-B` 和 `target_link_options`（3.13）。两处 `cmake_minimum_required` 改为 3.13，模板说明与 `build.ps1` 的提示同步改为 3.13。用 Kitware 官方 3.13.5、3.15.7 验证：sysroot 包自检全部通过，模板工程（MB_DDF、`libs\lib` 共享库、额外头文件目录）Debug、Release 编译通过并通过 `check-binary`，程序 RPATH 为 `$ORIGIN/lib`（`cmake-3.13-3.15.log`）。两个压缩包中只有这 4 个文件改变。
- **gdb 找不到工程库的符号**：板上的库按 SONAME 命名（`libtwice.so.1`），`libs\lib` 中可能叫 `libtwice.so`。现在编译时在 `build\aarch64\solib\` 按 SONAME 留一份副本，`launch.json` 让调试器到那里找。
- **程序参数**：`-ProgramArgs a,b` 经 `.bat` 或 VS Code 传入时会成为一个参数；改为一个用空格分隔的字符串 `-ProgramArgs "a b"`。
- **MB_DDF 自检计数**：MB_DDF 的主题在共享内存中保留以前运行发布的消息，新订阅者也会收到，曾显示“12 of 3”。模板和 sysroot 包的 MB_DDF 测试程序现在只统计带有本进程号的消息。

## 4. 未覆盖，需要在 Windows 电脑上确认

- **Windows PowerShell 5.1**：使用者在真实 Windows 电脑上已运行通过 sysroot 包的 `setup.cmd`、`selftest.cmd`（9 个程序全部通过），以及模板的编译、免密登录设置、对时；上面第 3 节的问题即在此发现并已修正。其余步骤（部署运行、F5 调试）待修正后在 Windows 上复测。
- **VS Code 界面**：任务、F5（C/C++ 扩展读取 `launch.json`）。组成部分已分别验证：`launch.json` 的内容和其中的 gdb 命令、F5 任务运行的 `debug.ps1 -ForegroundGdbserver`。
- **Wine 与真实 Windows 的差别**：杀毒软件、文件权限、控制台编码只在真实 Windows 上出现。
- **Qt 的 `mingw32-make.exe`**：用另一个 Windows 版 GNU make 代替验证了“MinGW Makefiles”方式，没有用 Qt 自带的那个。
- 实际 RK1 板：QEMU 使用与板子相同的 1.0 镜像，但 CPU 型号不同，也没有板上外设。

## 5. 文件

| 文件 | 内容 |
|---|---|
| `linux-sysroot-selftest.log` | 脚本语法解析，sysroot 包的 setup、selftest 输出 |
| `kernel-headers.txt` | 内核头文件的来源、签名、版本检查、在板上的运行 |
| `config-handling.txt` | 模板配置文件处理的各种情形 |
| `linux-template-build.log` | 模板工程 `build.ps1 debug`、`release` 的输出 |
| `wine-windows-tools.log`、`wine-check-binary.log` | Windows 版工具的编译记录和检查结果 |
| `qemu-board-test.json` | 1.0 镜像中运行、部署、调试的结果汇总 |
| `qemu-debug-run.txt`、`qemu-debug-background.txt`、`qemu-gdb-background.txt`、`qemu-debug-foreground.txt` | `debug.ps1` 各种用法和调试会话的输出 |
| `qemu-libs-regression.json` | 第 3 节第一个问题修正后的回归测试结果 |
| `cmake-3.13-3.15.log` | CMake 3.13.5、3.15.7 下的自检与模板编译 |
| `gdbserver-build.txt`、`windows-openssh-test.json`、`windows-scp-test.json`、`toolchain-equivalence.txt` | 沿用上一版（rk1-irtos-1.0-windows）的检查，对象未变 |
